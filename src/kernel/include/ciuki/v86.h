/* F1 V86 monitor; F3 extends this state, not a second execution path.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_V86_H
#define CIUKI_V86_H
#include <ciuki/arch.h>
#include <stddef.h>

#define V86_IF 0x200u
#define V86_TF 0x100u
#define V86_VM 0x20000u
#define V86_VIF 0x80000u
#define V86_VIP 0x100000u
#define V86_CF 1u
#define V86_ZF 0x40u
#define V86_EPERM 1
#define V86_EIO 5
#define V86_ETIMEDOUT 110

/* Intel SDM Vol. 3B fig. 23-4: these four words follow SS:ESP.
 * The protected-mode segment saves in tf are NOT the real-mode segments. */
struct v86_frame {
    struct trap_frame tf;
    uint32_t es, ds, fs, gs;
};
_Static_assert(offsetof(struct v86_frame, es) == 76, "V86 extended frame");
_Static_assert(sizeof(struct v86_frame) == 92, "V86 frame size");

enum v86_port_class { V86_CONTROLLER, V86_PIC, V86_PIT, V86_RTC, V86_PMTIMER, V86_PORT_CLASSES };
struct v86_port_rule { uint16_t first, last; enum v86_port_class kind; };
struct v86_pic {
    uint8_t irr, isr, imr, base, priority, init, icw1, icw3;
    bool read_isr, auto_eoi, rotate_auto, poll, special_mask, sfnm;
    /* Diagnostic age of each accepted, non-AEOI request. EOI/reinit and
     * the next acceptance delimit episodes; no timeout changes PIC state. */
    uint64_t service_tick[8];
    uint8_t stall_reported;
    /* fx-dukeirq: IR inputs whose IRR bit came from a pulse source
     * (v86_irq_raise). The request stays latched until INTA, the way
     * VPICD keeps a set request; a level device's withdrawal
     * (v86_irq_withdraw) never cancels it. */
    uint8_t pulse;
};
enum v86_insn { V86_INT, V86_IRET, V86_PUSHF, V86_POPF, V86_CLI,
                V86_STI, V86_IN, V86_OUT, V86_INS, V86_OUTS, V86_HLT, V86_INSNS };
struct v86_stats {
    uint64_t calls, io[V86_PORT_CLASSES], reflected_irqs, disallowed_io, timeouts;
    uint32_t delivered[16], last_vector; /* per-IRQ reflections (diagnostic) */
    uint64_t insn[V86_INSNS];
};
enum v86_state { V86_IDLE, V86_RUNNING, V86_HALTED, V86_DONE, V86_DISABLED };
struct v86_ops {
    /* Return a host pointer only after validating the WHOLE linear range.
     * No allocations, page faults or pointer into an unrelated address space. */
    void *(*memory)(void *arg, uint32_t linear, unsigned bytes, bool write);
    uint8_t (*in)(void *arg, uint16_t port);
    void (*out)(void *arg, uint16_t port, uint8_t value);
    void *arg;
};
struct v86 {
    struct v86_ops ops;
    /* Optional DOS services; absent for the serialized firmware VM. copy
     * validates complete ranges and transfers across noncontiguous private
     * pages. memory validates fetches and stack preflight. io returns -ENOSYS to
     * delegate PIC/PIT byte devices to this monitor. */
    int (*copy)(void *arg, uint32_t linear, void *buffer, unsigned bytes, bool write);
    int (*io)(void *arg, uint16_t port, unsigned width, bool write, uint32_t *value);
    int (*interrupt)(void *arg, struct v86_frame *frame, uint8_t vector);
    const struct v86_port_rule *ports;
    unsigned nports;
    struct v86_pic pic[2];
    struct v86_stats stats;
    enum v86_state state;
    uint64_t deadline, ticks;
    uint32_t max_call_ms; /* zero: ordinary 500 ms bound; firmware video: 2000 */
    bool vif, shadow;
    bool vme; /* session flags-image policy; firmware always false */
    uint16_t vflags; /* DOS VMs: guest-visible IOPL/NT (bits 12-14), never applied to the CPU */
    bool track_boundaries; /* DOS: software MOV-SS tracking, firmware unchanged */
    uint16_t shadow_cs, shadow_ip, shadow_next; /* shadow_next: successor of a MOV SS/POP SS shadow instruction */
    uint16_t sentinel_cs, sentinel_ip, sentinel_ss, sentinel_sp;
    uint16_t pit_latch[3];
    uint8_t pit_phase[3], pit_latched[3], rtc_index, rtc[128];
    /* fx-port61: firmware time in us (TSC); null: whole ticks. 61h bit 4
     * changes at most once per read and per elapsed 18-clock refresh period;
     * channel 2 and 61h bits 0-3 are virtual, never the physical PIT. */
    uint64_t (*clock_us)(void);
    uint64_t refresh_at, pit2_at, pit2_held;
    uint32_t pit2_reload;
    uint8_t port61, refresh, pit2_mode, pit2_access, pit2_write, pit2_byte;
    bool pit2_armed, pit2_triggered;
    bool rtc_valid;
    bool qemu_pmtimer; /* validated QEMU: virtual read-only INL 0608h */
    int result;
    struct { uint32_t cs, ip, vector, address; uint8_t bytes[15], count; } fault;
    /* fx-25 diagnostics of the last call: the state when it was aborted
     * (RUNNING or HALTED), its final SS:SP, and the denied port if any. */
    enum v86_state abort_state;
    uint16_t abort_ss, abort_sp, denied_port;
    uint8_t denied_width;
    bool denied, denied_write;
    uint32_t far_returns; /* calls completed by RETF/RETF 2 to the sentinel */
};
/* The monitor owns virtual IF between CPU boundaries. Native VME owns the
 * saved EFLAGS.VIF while the guest runs; import it once on entry and export
 * it after all host edits, including mode changes and callback returns.
 * Firmware and the no-VME path use the same accessor. */
static inline bool v86_vif(const struct v86 *v) { return v->vif; }
static inline void v86_set_vif(struct v86 *v, bool enabled) { v->vif = enabled; }
static inline void v86_flags_export(const struct v86 *v, struct v86_frame *f, bool pending)
{
    f->tf.eflags = (f->tf.eflags & ~(V86_VIF | V86_VIP)) |
        (v86_vif(v) ? V86_VIF : 0u) | (pending ? V86_VIP : 0u);
}
static inline void v86_flags_import(struct v86 *v, const struct v86_frame *f)
{
    v86_set_vif(v, (f->tf.eflags & V86_VIF) != 0);
}
void v86_init(struct v86 *v, const struct v86_ops *ops);
int v86_begin(struct v86 *v, uint64_t now, uint32_t ticks);
int v86_check_deadline(struct v86 *v, uint64_t now);
int v86_abort(struct v86 *v, const struct v86_frame *f, int error);
int v86_io(struct v86 *v, uint16_t port, unsigned width, bool write, uint32_t *value);
/* fx-port61: 1193182 Hz PIT clocks of the monitor's clock (firmware 40:6C). */
uint64_t v86_pit_clocks(const struct v86 *v);
int dosvm_pic_eligible(const struct v86_pic *);
uint8_t dosvm_pic_register(struct v86_pic *, bool, bool, uint8_t);
void dosvm_pic_accept(struct v86_pic *, unsigned);
void dosvm_pic_cascade(struct v86 *);
int dosvm_pic_pending(const struct v86 *);
uint8_t dosvm_pic_ack(struct v86 *);
void v86_irq_raise(struct v86 *v, unsigned irq);
/* fx-dukeirq: a level device's output (SB16 DSP, 16550, DP8390, 8042).
 * request: the rising edge of the device line sets IRR. withdraw: the
 * line fell before INTA, so the 8259A's transparent request latch drops
 * the IRR bit (Intel 8259A data sheet, "Edge and Level Triggered Modes";
 * VPICD_Clear_Int_Request), unless a pulse source latched the same IR. */
void v86_irq_request(struct v86 *v, unsigned irq);
void v86_irq_withdraw(struct v86 *v, unsigned irq);
/* PIC arbitration only, independent of the current call's virtual IF. */
int v86_irq_pending(const struct v86 *v);
int v86_irq_deliver(struct v86 *v, struct v86_frame *f);
int v86_reflect(struct v86 *v, struct v86_frame *f, uint8_t vector);
/* 0: resume, 1: sentinel complete, 2: halted, negative: disabled. */
int v86_emulate(struct v86 *v, struct v86_frame *f);
/* fx-acc27: the CR0 value a DOS VM reads with MOV r32,CR0 (PE, MP, ET, NE,
 * PG; never the lazy-FPU TS bit) and the only value it may write back. */
#define V86_GUEST_CR0 0x80000033u
uint32_t *v86_gpr(struct v86_frame *f, unsigned index); /* ModRM r/m order */
int v86_debug_step(struct v86 *v, struct v86_frame *f);
void v86_prepare_return(struct v86 *, struct v86_frame *);
void v86_retire_shadow(struct v86 *, const struct v86_frame *);

#endif
