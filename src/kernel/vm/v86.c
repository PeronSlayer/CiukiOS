/* Intel SDM Vol. 3B ch. 23 (VME/PVI off, IOPL=0, denied TSS bitmap):
 * https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf
 * Intel 8259A, ICW/OCW and fully nested priorities, pp. 9-18:
 * https://www.scs.stanford.edu/10wi-cs140/pintos/specs/8259A.pdf
 * Independent implementation; no upstream firmware code copied.
 * All memory and physical I/O is behind the same checked boundary in T0
 * and the kernel. One string element per trap bounds monitor work.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/v86.h>

static const struct v86_port_rule input_ports[] = {
    {0x60, 0x60, V86_CONTROLLER}, {0x64, 0x64, V86_CONTROLLER},
    {0x20, 0x21, V86_PIC}, {0xA0, 0xA1, V86_PIC},
    {0x40, 0x43, V86_PIT}, {0x61, 0x61, V86_PIT},
    {0x70, 0x71, V86_RTC},
};

void v86_init(struct v86 *v, const struct v86_ops *ops)
{
    memset(v, 0, sizeof(*v));
    v->ops = *ops;
    v->ports = input_ports;
    v->nports = ARRAY_SIZE(input_ports);
    v->pic[0].base = 8;
    v->pic[1].base = 0x70;
    v->pic[0].imr = (uint8_t)~((1u << 1) | (1u << 2));
    v->pic[1].imr = (uint8_t)~(1u << 4);
    v->pic[0].priority = v->pic[1].priority = 7;
}

int v86_begin(struct v86 *v, uint64_t now, uint32_t ticks)
{
    if (v->state == V86_DISABLED)
        return -V86_EIO;
    if (v->state == V86_RUNNING || v->state == V86_HALTED || !ticks || ticks > (v->max_call_ms ? v->max_call_ms : 500))
        return -EINVAL;
    v->state = V86_RUNNING;
    v->ticks = now;
    v->deadline = now + ticks;
    v86_set_vif(v, true);
    v->shadow = false;
    v->result = 0;
    memset(&v->fault, 0, sizeof(v->fault));
    v->abort_state = V86_IDLE; v->abort_ss = v->abort_sp = 0;
    v->denied = v->denied_write = false; v->denied_port = 0; v->denied_width = 0;
    v->stats.calls++;
    return 0;
}

int v86_abort(struct v86 *v, const struct v86_frame *f, int error)
{
    if (v->state == V86_DISABLED && (!f || v->fault.count))
        return v->result;
    if (v->state != V86_DISABLED) v->abort_state = v->state;
    v->state = V86_DISABLED;
    v->result = error;
    memset(&v->fault, 0, sizeof(v->fault));
    if (f) {
        v->fault.cs = f->tf.cs;
        v->fault.ip = f->tf.eip;
        v->fault.vector = f->tf.vector;
        v->abort_ss = (uint16_t)f->tf.user_ss; v->abort_sp = (uint16_t)f->tf.user_esp;
        for (unsigned i = 0; i < sizeof(v->fault.bytes) && f->tf.eip + i <= 0xFFFF; i++) {
            uint8_t *p = v->ops.memory(v->ops.arg, (f->tf.cs << 4) + f->tf.eip + i, 1, false);
            if (!p)
                break;
            v->fault.bytes[v->fault.count++] = *p;
        }
    }
    return error;
}

int v86_check_deadline(struct v86 *v, uint64_t now)
{
    v->ticks = now;
    if ((v->state == V86_RUNNING || v->state == V86_HALTED) && now - v->deadline < (1ull << 63)) {
        v->stats.timeouts++;
        return v86_abort(v, 0, -V86_ETIMEDOUT);
    }
    return v->state == V86_DISABLED ? v->result : 0;
}

/* fx-port61 (docs/validation/fx-port61.md). Intel 82801DB ICH4 datasheet
 * 290744-001 5.6 and 9.7.1: counter 1 (count 18, mode 2) paces refresh,
 * NMI_SC bit 4 REF_TOGGLE changes once per refresh request, bit 5 is counter
 * 2 OUT. The IBM PC AT BIOS WAITF counts each bit 4 change as 15.085737 us.
 * Elapsed time comes from the TSC, never from the 1 ms tick alone. */
uint64_t v86_pit_clocks(const struct v86 *v)
{
    uint64_t us = v->clock_us ? v->clock_us() : v->ticks * 1000u;
    return us / 1000000u * 1193182u + us % 1000000u * 1193182u / 1000000u;
}

/* Channels 0/1 and an unprogrammed channel 2: one free-running 65536 count
 * (square-wave OUT). Firmware programming of channel 2 drives a virtual
 * 8254 counter gated by virtual 61h bit 0 (Intel 8254 modes 0-5). */
static uint16_t pit_count(const struct v86 *v, unsigned ch, uint64_t clocks, bool *out)
{
    *out = !(clocks & 0x8000);
    if (ch != 2 || !v->pit2_access) return (uint16_t)(0u - clocks);
    uint32_t n = v->pit2_reload, m = v->pit2_mode;
    bool gate = v->port61 & 1, paused = (m == 0 || m == 4) && !gate;
    *out = m != 0;
    if (!v->pit2_armed || (!paused && m != 0 && m != 4 && !v->pit2_triggered)) return (uint16_t)n;
    uint64_t e = paused ? v->pit2_held : clocks - v->pit2_at;
    if (e >= (1ull << 63)) return (uint16_t)n; /* one CLK before the count loads */
    if (m == 2 || m == 3) {
        uint32_t p = (uint32_t)(e % n), half = (n + 1) / 2;
        *out = m == 2 ? p != n - 1 : p < half;
        return (uint16_t)(m == 2 ? n - p : p < half ? n - 2 * p : (n & ~1u) - 2 * (p - half));
    }
    *out = m == 0 || m == 1 ? e >= n : e != n;
    return (uint16_t)(n - e);
}

static void pit2_gate(struct v86 *v, bool gate, uint64_t clocks)
{
    if (gate == (v->port61 & 1) || !v->pit2_access || !v->pit2_armed) return;
    unsigned m = v->pit2_mode;
    if (m == 0 || m == 4) {
        if (gate) v->pit2_at = clocks - v->pit2_held;
        else { uint64_t e = clocks - v->pit2_at; v->pit2_held = e < (1ull << 63) ? e : 0; }
    } else if (gate) { v->pit2_triggered = true; v->pit2_at = clocks + 1; }
    else if (m == 2 || m == 3) v->pit2_triggered = false;
}

static void pit2_load(struct v86 *v, uint32_t n, uint64_t clocks)
{
    unsigned m = v->pit2_mode;
    v->pit2_reload = n ? n : 65536; v->pit2_armed = true; v->pit2_held = 0;
    v->pit2_triggered = m == 0 || m == 4 || ((m == 2 || m == 3) && (v->port61 & 1));
    v->pit2_at = clocks + 1; /* the count transfers one CLK after the write */
}

static uint8_t pit_io(struct v86 *v, uint16_t port, bool write, uint8_t value)
{
    uint64_t clocks = v86_pit_clocks(v);
    bool out;
    if (write) {
        /* Programming never reaches the physical PIT or speaker: counter
         * latches and read-back count latches for all channels, a virtual
         * channel 2 and 61h bits 0-3; channel 0/1 programming is ignored. */
        unsigned ch = value >> 6;
        if (port == 0x43 && (ch < 3 ? !(value & 0x30) : !(value & 0x20)))
            for (unsigned i = 0; i < 3; i++) {
                if ((ch < 3 ? i != ch : !(value & (2u << i))) || v->pit_latched[i]) continue;
                v->pit_latch[i] = pit_count(v, i, clocks, &out);
                v->pit_latched[i] = i == 2 && (v->pit2_access == 1 || v->pit2_access == 2) ? 1 : 2;
                v->pit_phase[i] = v->pit2_access == 2 && i == 2;
            }
        else if (port == 0x43 && ch == 2) {
            v->pit2_access = value >> 4 & 3; v->pit2_mode = value >> 1 & 7;
            if (v->pit2_mode >= 6) v->pit2_mode -= 4;
            v->pit2_armed = v->pit2_triggered = false; v->pit2_write = 0;
            v->pit_latched[2] = 0; v->pit_phase[2] = v->pit2_access == 2;
        } else if (port == 0x42 && v->pit2_access) {
            if (v->pit2_access == 3 && !v->pit2_write) { v->pit2_byte = value; v->pit2_write = 1; }
            else {
                pit2_load(v, v->pit2_access == 1 ? value : v->pit2_access == 2 ? (uint32_t)value << 8 :
                          v->pit2_byte | (uint32_t)value << 8, clocks);
                v->pit2_write = 0;
            }
        } else if (port == 0x61) {
            pit2_gate(v, value & 1, clocks);
            v->port61 = value & 0x0F;
        }
        return 0;
    }
    if (port == 0x61) {
        /* At most one change per read, after a whole elapsed period: a
         * slow poller never sees more changes than refresh requests. */
        uint64_t d = clocks - v->refresh_at;
        if (d >= 18 && d < (1ull << 63)) { v->refresh ^= 0x10; v->refresh_at = clocks - d % 18; }
        else if (d >= (1ull << 63)) v->refresh_at = clocks;
        pit_count(v, 2, clocks, &out);
        return (uint8_t)(v->port61 | v->refresh | (out ? 0x20 : 0));
    }
    if (port == 0x43)
        return 0;
    unsigned ch = port - 0x40;
    uint16_t count = v->pit_latched[ch] ? v->pit_latch[ch] : pit_count(v, ch, clocks, &out);
    uint8_t result = (uint8_t)(count >> (v->pit_phase[ch] * 8));
    if (ch != 2 || v->pit2_access == 3 || !v->pit2_access) v->pit_phase[ch] ^= 1;
    if (v->pit_latched[ch])
        v->pit_latched[ch]--;
    return result;
}

int v86_io(struct v86 *v, uint16_t port, unsigned width, bool write, uint32_t *value)
{
    if (width != 1 && width != 2 && width != 4)
        return -EINVAL;
    if (v->io) {
        int rc = v->io(v->ops.arg, port, width, write, value);
        if (rc != -ENOSYS)
            return rc;
    }
    /* SeaBIOS rel-1.16.3 qemu_cfg_init selects PMBASE=0600h for QEMU's
     * etc/table-loader; piix4_pm_setup uses PMBASE+8, timer_read does INL.
     * PS/2 reply waits need this port even when no power service is enabled.
     * https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/fw/paravirt.c
     * https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/fw/pciinit.c
     * https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/hw/timer.c
     * Virtual counter ONLY: 24 bits, 3 PM cycles per PIT cycle (SeaBIOS
     * PMTIMER_TO_PIT) of the monitor's microsecond clock. No physical ACPI
     * access, writes or adjacent ports.
     * Physical notebooks and ordinary VMs never enable this QEMU policy. */
    if (v->qemu_pmtimer && port == 0x608 && width == 4 && !write) {
        *value = (uint32_t)(v86_pit_clocks(v) * 3u) & 0xFFFFFFu; /* fx-port61: same clock */
        v->stats.io[V86_PMTIMER]++;
        return 0;
    }
    /* 8042/8259/PIT/CMOS are byte devices. Decode all CPU widths, but refuse
     * a multi-byte bus transaction rather than split it across device owners. */
    if (width != 1)
        goto denied;
    for (unsigned i = 0; i < v->nports; i++) {
        const struct v86_port_rule *r = &v->ports[i];
        if (port < r->first || port > r->last)
            continue;
        v->stats.io[r->kind]++;
        uint8_t b = (uint8_t)*value;
        switch (r->kind) {
        case V86_CONTROLLER:
            if (write)
                v->ops.out(v->ops.arg, port, b);
            else
                b = v->ops.in(v->ops.arg, port);
            break;
        case V86_PIC: b = dosvm_pic_register(&v->pic[port >= 0xA0], port & 1, write, b); dosvm_pic_cascade(v); break;
        case V86_PIT: b = pit_io(v, port, write, b); break;
        case V86_RTC:
            if (write) {
                if (port == 0x70)
                    v->rtc_index = b; /* virtual index only, including NMI bit */
            } else {
                if (!v->rtc_valid) {
                    klog("[v86] step=io error=%d port=%04x width=%u write=0 reason=rtc_cache_missing index=%02x",
                         -V86_EIO, port, width, v->rtc_index);
                    return -V86_EIO; /* no fabricated cached RTC */
                }
                b = port == 0x70 ? v->rtc_index : v->rtc[v->rtc_index & 0x7F];
            }
            break;
        default: goto denied;
        }
        if (!write)
            *value = b;
        return 0;
    }
denied:
    v->stats.disallowed_io++;
    v->denied = true; v->denied_port = port; v->denied_width = (uint8_t)width; v->denied_write = write;
    klog("[v86] step=io error=%d port=%04x width=%u write=%u value=%08x reason=policy",
         -V86_EPERM, port, width, write, *value);
    return -V86_EPERM;
}

static void *segmem(struct v86 *v, uint32_t seg, uint32_t off, unsigned n, bool write)
{
    if (seg > 0xFFFF || off > 0xFFFF || n > 0x10000u - off)
        return 0;
    return v->ops.memory(v->ops.arg, (seg << 4) + off, n, write);
}

static uint32_t getword(const uint8_t *p, unsigned width)
{
    uint32_t x = 0;
    for (unsigned i = 0; i < width; i++)
        x |= (uint32_t)p[i] << (i * 8);
    return x;
}

static void putword(uint8_t *p, unsigned width, uint32_t x)
{
    for (unsigned i = 0; i < width; i++)
        p[i] = (uint8_t)(x >> (i * 8));
}

static int copyseg(struct v86 *v, uint32_t seg, uint32_t off, void *buf, unsigned n, bool write)
{
    /* The copy hook validates the complete range itself. Calling memory
     * first repeats the DOS page walk without providing a usable pointer. */
    if (seg > 0xFFFF || off > 0xFFFF || n > 0x10000u - off) return -EFAULT;
    if (v->copy)
        return v->copy(v->ops.arg, (seg << 4) + off, buf, n, write);
    void *p = segmem(v, seg, off, n, write);
    if (!p)
        return -EFAULT;
    if (write)
        memcpy(p, buf, n);
    else
        memcpy(buf, p, n);
    return 0;
}

/* f3-04: a 386 in real mode keeps FLAGS bits 12-14 that POPF/IRET load;
 * 8086/286 detection (DOS/16M, DOS/4GW: "protected mode available only
 * with 386 or 486") sets them and reads them back with PUSHF. DOS VMs keep
 * them as virtual state on the legacy software path. The fx-vme native
 * policy reports IOPL=3 and ignores IOPL writes, including monitor fallbacks;
 * the CPU always runs the guest with physical IOPL 0, NT 0 on return. */
static uint32_t guest_flags(const struct v86 *v, const struct v86_frame *f)
{
    return (f->tf.eflags & (v->track_boundaries ? (0xCD5u & ~V86_TF) : 0xCD5u)) | 2u | (v86_vif(v) ? V86_IF : 0) |
           (v->track_boundaries ? (v->vme ? (0x3000u | (v->vflags & 0x4000u)) : v->vflags) : 0u);
}

static void set_flags(struct v86 *v, struct v86_frame *f, uint32_t flags)
{
    v86_set_vif(v, !!(flags & V86_IF));
    if (v->track_boundaries) v->vflags = (uint16_t)((flags & 0x4000u) |
        (v->vme ? 0x3000u : (flags & 0x3000u)));
    /* IOPL, NT, VM, VIF/VIP and guest TF never control the host return. */
    f->tf.eflags = (flags & 0xCD5u) | V86_VM | V86_IF | 2u;
}

static void setlow(uint32_t *reg, uint32_t value)
{
    *reg = (*reg & 0xFFFF0000u) | (uint16_t)value;
}

int v86_reflect(struct v86 *v, struct v86_frame *f, uint8_t vector)
{
    uint8_t ivt[4], slot[6];
    uint16_t sp = (uint16_t)(f->tf.user_esp - 6);
    bool packed = sp <= 0xFFFA;
    bool stack = packed ? segmem(v, f->tf.user_ss, sp, 6, true) != 0 :
        segmem(v, f->tf.user_ss, sp, 2, true) &&
        segmem(v, f->tf.user_ss, (uint16_t)(sp + 2), 2, true) &&
        segmem(v, f->tf.user_ss, (uint16_t)(sp + 4), 2, true);
    if (copyseg(v, 0, (uint32_t)vector * 4, ivt, 4, false) || !stack)
        return v86_abort(v, f, -EFAULT);
    uint32_t ip = getword(ivt, 2), cs = getword(ivt + 2, 2);
    if (!segmem(v, cs, ip, 1, false))
        return v86_abort(v, f, -EFAULT);
    putword(slot, 2, f->tf.eip);
    putword(slot + 2, 2, f->tf.cs);
    putword(slot + 4, 2, guest_flags(v, f));
    if (packed) {
        if (copyseg(v, f->tf.user_ss, sp, slot, 6, true)) goto fault;
    } else for (unsigned i = 0; i < 3; i++)
        if (copyseg(v, f->tf.user_ss, (uint16_t)(sp + i * 2), slot + i * 2, 2, true)) goto fault;
    setlow(&f->tf.user_esp, sp);
    f->tf.eip = ip;
    f->tf.cs = cs;
    v86_set_vif(v, false);
    v->shadow = false;
    f->tf.eflags &= ~V86_TF;
    v->state = V86_RUNNING;
    return 0;
fault:
    return v86_abort(v, f, -EFAULT);
}

void v86_irq_raise(struct v86 *v, unsigned irq)
{
    if (irq < 16) {
        v->pic[irq >> 3].irr |= 1u << (irq & 7);
        v->pic[irq >> 3].pulse |= 1u << (irq & 7);
    }
    dosvm_pic_cascade(v);
}
void v86_irq_request(struct v86 *v, unsigned irq)
{
    if (irq < 16)
        v->pic[irq >> 3].irr |= 1u << (irq & 7);
    dosvm_pic_cascade(v);
}
/* fx-dukeirq: "If the IR input goes LOW before [the first INTA] a DEFAULT
 * IR7 will occur"; the request latch is transparent (8259A data sheet,
 * Figure 9). INT and INTA are one transaction here, so a request that
 * falls before delivery simply no longer exists: no vector, no ISR bit.
 * A slave whose last request fell drops the master's IR2 input with it. */
void v86_irq_withdraw(struct v86 *v, unsigned irq)
{
    if (irq >= 16) return;
    struct v86_pic *p = &v->pic[irq >> 3];
    uint8_t bit = (uint8_t)(1u << (irq & 7));
    if (!(p->pulse & bit)) p->irr &= (uint8_t)~bit;
    if (irq >= 8 && !(v->pic[0].pulse & 4u) && dosvm_pic_eligible(&v->pic[1]) < 0)
        v->pic[0].irr &= (uint8_t)~4u;
    dosvm_pic_cascade(v);
}

int v86_irq_pending(const struct v86 *v) { return dosvm_pic_pending(v); }

int v86_irq_deliver(struct v86 *v, struct v86_frame *f)
{
    if (!v86_vif(v) || v->shadow) return 0;
    dosvm_pic_cascade(v);
    int irq = dosvm_pic_pending(v);
    if (irq < 0) return 0;
    uint8_t vector = v->pic[irq >> 3].base + (irq & 7);
    int rc = v86_reflect(v, f, vector);
    if (rc) return rc;
    dosvm_pic_ack(v);
    v->stats.reflected_irqs++;
    v->stats.delivered[irq & 15]++; v->stats.last_vector = vector;
    return 1;
}

/* DOS uses TF to observe instruction boundaries. MOV SS/POP SS suppress #DB
 * until their successor; arm the software shadow before that pair executes.
 * A fault/trap in the successor therefore sees the shadow too. */
/* Length of the MOV SS/POP SS instruction at cs:ip, prefixes included, or 0
 * when that instruction is neither (16-bit and 67h-prefixed 32-bit ModRM). */
static unsigned stack_switch_len(struct v86 *v, uint16_t cs, uint32_t ip)
{
    bool addr32 = false;
    for (unsigned n = 0; n < 15; n++) {
        uint8_t *p = segmem(v, cs, ip + n, 1, false);
        if (!p) return 0;
        uint8_t op = *p;
        if (op == 0x67) { addr32 = true; continue; }
        if (op == 0x66 || op == 0x26 || op == 0x2E || op == 0x36 ||
            op == 0x3E || op == 0x64 || op == 0x65 || op == 0xF2 || op == 0xF3) continue;
        if (op == 0x17) return n + 1;
        if (op != 0x8E) return 0;
        p = segmem(v, cs, ip + n + 1, 1, false);
        if (!p || (*p & 0x38) != 0x10) return 0;
        unsigned mod = *p >> 6, rm = *p & 7, extra = 0;
        if (mod != 3) {
            if (!addr32) extra = mod == 1 ? 1 : mod == 2 || rm == 6 ? 2 : 0;
            else {
                extra = mod == 1 ? 1 : mod == 2 ? 4 : rm == 5 ? 4 : 0;
                if (rm == 4) {
                    uint8_t *sib = segmem(v, cs, ip + n + 2, 1, false);
                    if (!sib) return 0;
                    extra += 1 + (mod == 0 && (*sib & 7) == 5 ? 4 : 0);
                }
            }
        }
        return n + 2 + extra;
    }
    return 0;
}
static void shadow_arm(struct v86 *v, uint16_t cs, uint32_t ip)
{
    v->shadow = true; v->shadow_cs = cs; v->shadow_ip = (uint16_t)ip;
    unsigned len = stack_switch_len(v, cs, ip);
    v->shadow_next = (uint16_t)(len ? ip + len : ip);
}
/* f3-06: single-step only while an instruction boundary matters: a software
 * IRQ is pending for an enabled guest, including an outstanding software
 * STI/MOV-SS shadow. An idle shadow is retained without TF and retired at
 * the next observed boundary. Otherwise V86 code runs natively:
 * every V86 instruction that can set IF (STI, POPF, IRET, INT) traps at
 * IOPL 0, a host IRQ is itself a delivery point (dosvm_tick runs first), and
 * a trapped instruction after MOV SS is emulated before any delivery. The
 * f3-00 policy stepped every instruction (one #DB each), which made DOS
 * file I/O under DOS/4GW (DOOM's WAD loading) and real-mode games run at
 * exception rate (measured: 687 M #DB in 700 M guest instructions). */
void v86_prepare_return(struct v86 *v, struct v86_frame *f)
{
    if (!v->track_boundaries) return;
    if (!v->shadow && stack_switch_len(v, f->tf.cs, f->tf.eip)) shadow_arm(v, f->tf.cs, f->tf.eip);
    if (v86_vif(v) && v86_irq_pending(v) >= 0) f->tf.eflags |= V86_TF;
    else f->tf.eflags &= ~V86_TF;
}
void v86_retire_shadow(struct v86 *v, const struct v86_frame *f)
{
    if (!v->track_boundaries || !v->shadow) return;
    if (f->tf.cs == v->shadow_cs && (f->tf.eip == v->shadow_ip ||
        (v->shadow_next != v->shadow_ip && f->tf.eip == v->shadow_next))) return;
    v->shadow = false;
}
int v86_debug_step(struct v86 *v, struct v86_frame *f)
{
    if (!v->shadow && !v->track_boundaries) return v86_abort(v, f, -EFAULT);
    /* QEMU TCG (11.1.1) raises the single-step trap right after MOV SS/POP SS
     * instead of after its successor (observed in f3-01's shadow case on
     * 2026-10-11): keep the shadow across that one boundary; the successor's
     * own boundary or trap clears it. Real CPUs never reach this branch. */
    if (v->shadow && v->track_boundaries && f->tf.cs == v->shadow_cs &&
        f->tf.eip == v->shadow_next && v->shadow_next != v->shadow_ip) {
        v->shadow_next = v->shadow_ip;
        return 0;
    }
    if (!v->track_boundaries || f->tf.cs != v->shadow_cs || f->tf.eip != v->shadow_ip) v->shadow = false;
    if (!v->track_boundaries) f->tf.eflags &= ~V86_TF;
    return 0;
}

/* fx-acc27: MOV r32,CR0 and MOV CR0,r32 (0F 20 /r, 0F 22 /r; Intel SDM
 * vol. 2, MOV-Move to/from Control Registers: the r/m field is always a
 * general register, operand-size prefixes are ignored) are privileged, so
 * in V86 mode they raise #GP(0). Real-mode DOS extenders read CR0 before
 * choosing a host: PMODE/W 1.33 saves "the real mode value of CR0" in its
 * startup under every host, DPMI included, and compares it again in its
 * termination handler (pmodewe.asm, github.com/amindlost/pmodew). V86
 * monitors therefore emulate these accesses: Jemm (src/EMU.ASM) emulates
 * 0F 20..23 for V86 clients, and Windows 9x DOS boxes run PMODE/W programs.
 * The VM sees one stable value (PE, MP, ET, NE and PG; never the lazy-FPU
 * TS bit) and may write back exactly that value. Any other control
 * register or a change of CR0 stays a fault: no V86 program may switch
 * modes or paging behind the monitor. */
uint32_t *v86_gpr(struct v86_frame *f, unsigned index)
{
    switch (index & 7) {
    case 0: return &f->tf.eax;
    case 1: return &f->tf.ecx;
    case 2: return &f->tf.edx;
    case 3: return &f->tf.ebx;
    case 4: return &f->tf.user_esp;
    case 5: return &f->tf.ebp;
    case 6: return &f->tf.esi;
    default: return &f->tf.edi;
    }
}
int v86_emulate(struct v86 *v, struct v86_frame *f)
{
    bool op32 = false, addr32 = false, rep = false;
    uint32_t seg = f->ds;
    unsigned len = 0;
    uint8_t op;
    for (;;) {
        uint8_t *p = len < 15 ? segmem(v, f->tf.cs, f->tf.eip + len, 1, false) : 0;
        if (!p)
            return v86_abort(v, f, -EFAULT);
        op = *p;
        len++;
        switch (op) {
        case 0x66: op32 = true; continue;
        case 0x67: addr32 = true; continue;
        case 0xF2: case 0xF3: rep = true; continue;
        case 0x26: seg = f->es; continue;
        case 0x2E: seg = f->tf.cs; continue;
        case 0x36: seg = f->tf.user_ss; continue;
        case 0x3E: seg = f->ds; continue;
        case 0x64: seg = f->fs; continue;
        case 0x65: seg = f->gs; continue;
        default: break;
        }
        break;
    }
    unsigned width = op32 ? 4 : 2;
    uint32_t next = (uint16_t)(f->tf.eip + len), value;
    uint16_t sp = (uint16_t)f->tf.user_esp;
    uint8_t *p, buf[12];
    bool old_shadow = v->shadow;
    uint32_t instruction_ip = f->tf.eip, instruction_cs = f->tf.cs;
    int rc = 0;
    switch (op) {
    case 0xCD: case 0xCC: case 0xCE: {
        uint8_t vector = op == 0xCC ? 3 : 4;
        if (op == 0xCD) {
            p = len < 15 ? segmem(v, f->tf.cs, f->tf.eip + len, 1, false) : 0;
            if (!p)
                goto fault;
            vector = *p;
            next = (uint16_t)(next + 1);
        }
        if (op == 0xCE && !(f->tf.eflags & 0x800))
            break;
        /* Firmware-internal INTs use the IVT, including INT15/4F keyboard
         * hooks. biosvm_call enforces the kernel-entry allowlist; the call
         * deadline, mapped memory and I/O policy still bound this execution. */
        v->stats.insn[V86_INT]++;
        f->tf.eip = next;
        if (v->interrupt) {
            rc = v->interrupt(v->ops.arg, f, vector);
            if (rc != -ENOSYS) {
                if (old_shadow) { v->shadow = false; f->tf.eflags &= ~V86_TF; }
                return rc < 0 ? v86_abort(v, f, rc) : rc;
            }
        }
        return v86_reflect(v, f, vector);
    }
    case 0xCF: {
        if (sp <= 0x10000u - 3 * width) {
            if (copyseg(v, f->tf.user_ss, sp, buf, 3 * width, false)) goto fault;
        } else {
            /* Each slot must fit even when the next slot wraps SP. */
            for (unsigned i = 0; i < 3; i++)
                if (!segmem(v, f->tf.user_ss, (uint16_t)(sp + width * i), width, false)) goto fault;
            for (unsigned i = 0; i < 3; i++)
                if (copyseg(v, f->tf.user_ss, (uint16_t)(sp + width * i), buf + width * i, width, false)) goto fault;
        }
        uint32_t ip = getword(buf, width), cs = getword(buf + width, width);
        value = getword(buf + width * 2, width);
        if (ip > 0xFFFF || cs > 0xFFFF || !segmem(v, cs, ip, 1, false))
            goto fault;
        v->stats.insn[V86_IRET]++;
        f->tf.eip = ip;
        f->tf.cs = cs;
        setlow(&f->tf.user_esp, sp + width * 3);
        set_flags(v, f, value);
        v->shadow = false;
        if (cs == v->sentinel_cs && ip == v->sentinel_ip &&
            f->tf.user_ss == v->sentinel_ss && (uint16_t)f->tf.user_esp == v->sentinel_sp) {
            v->state = V86_DONE;
            return 1;
        }
        return 0;
    }
    case 0x9C:
        sp = (uint16_t)(sp - width);
        p = segmem(v, f->tf.user_ss, sp, width, true);
        if (!p)
            goto fault;
        putword(buf, width, guest_flags(v, f));
        if (copyseg(v, f->tf.user_ss, sp, buf, width, true)) goto fault;
        setlow(&f->tf.user_esp, sp);
        v->stats.insn[V86_PUSHF]++;
        break;
    case 0x9D:
        p = segmem(v, f->tf.user_ss, sp, width, false);
        if (!p)
            goto fault;
        if (copyseg(v, f->tf.user_ss, sp, buf, width, false)) goto fault;
        set_flags(v, f, getword(buf, width));
        setlow(&f->tf.user_esp, sp + width);
        v->stats.insn[V86_POPF]++;
        break;
    case 0xFA:
        v86_set_vif(v, false);
        v->stats.insn[V86_CLI]++;
        break;
    case 0xFB:
        v->shadow = !v86_vif(v);
        v86_set_vif(v, true);
        if (v->shadow && (!v->track_boundaries || v86_irq_pending(v) >= 0))
            f->tf.eflags |= V86_TF; /* retire the next instruction before injecting */
        else
            f->tf.eflags &= ~V86_TF;
        if (v->shadow) shadow_arm(v, f->tf.cs, next);
        v->stats.insn[V86_STI]++;
        f->tf.eip = next;
        return 0;
    case 0xF4:
        /* fx-25: a far return (RETF 2, or RETF leaving the saved FLAGS)
         * to the firmware sentinel ends the call like the emulated IRET
         * below. RETF is not IOPL-sensitive and never traps (Intel SDM
         * Vol. 3B ch. 20); only the sentinel's HLT does. The live flags are
         * the result, as RETF 2 intends. DOS VMs have no sentinel. */
        if (v->sentinel_cs && len == 1 && f->tf.cs == v->sentinel_cs && f->tf.eip == v->sentinel_ip &&
            f->tf.user_ss == v->sentinel_ss && (sp == v->sentinel_sp || sp == (uint16_t)(v->sentinel_sp - 2))) {
            v->stats.insn[V86_HLT]++;
            v->far_returns++;
            v->shadow = false;
            v->state = V86_DONE;
            return 1;
        }
        v->state = V86_HALTED;
        v->stats.insn[V86_HLT]++;
        rc = 2;
        break;
    case 0xE4: case 0xE5: case 0xE6: case 0xE7:
    case 0xEC: case 0xED: case 0xEE: case 0xEF: {
        uint16_t port = (uint16_t)f->tf.edx;
        if (op < 0xE8) {
            p = len < 15 ? segmem(v, f->tf.cs, f->tf.eip + len, 1, false) : 0;
            if (!p)
                goto fault;
            port = *p;
            next = (uint16_t)(next + 1);
        }
        if (!(op & 1))
            width = 1;
        bool write = !!(op & 2);
        value = f->tf.eax;
        rc = v86_io(v, port, width, write, &value);
        if (rc)
            return v86_abort(v, f, rc);
        if (!write) {
            uint32_t mask = width == 4 ? UINT32_MAX : (1u << (width * 8)) - 1;
            f->tf.eax = (f->tf.eax & ~mask) | (value & mask);
        }
        v->stats.insn[write ? V86_OUT : V86_IN]++;
        break;
    }
    case 0x6C: case 0x6D: case 0x6E: case 0x6F: {
        bool write = !!(op & 2);
        uint32_t count = addr32 ? f->tf.ecx : (uint16_t)f->tf.ecx;
        if (rep && !count)
            break;
        if (!(op & 1))
            width = 1;
        uint32_t *index = write ? &f->tf.esi : &f->tf.edi;
        uint32_t off = addr32 ? *index : (uint16_t)*index;
        p = segmem(v, write ? seg : f->es, off, width, !write);
        if (!p)
            goto fault; /* validate INS destination before its physical read */
        if (write && copyseg(v, seg, off, buf, width, false)) goto fault;
        value = write ? getword(buf, width) : 0;
        rc = v86_io(v, (uint16_t)f->tf.edx, width, write, &value);
        if (rc)
            return v86_abort(v, f, rc);
        if (!write) {
            putword(buf, width, value);
            if (copyseg(v, f->es, off, buf, width, true)) goto fault;
        }
        off += (f->tf.eflags & 0x400) ? 0u - width : width;
        if (addr32)
            *index = off;
        else
            setlow(index, off);
        if (rep) {
            if (addr32)
                f->tf.ecx = --count;
            else
                setlow(&f->tf.ecx, --count);
            if (count)
                next = f->tf.eip;
        }
        v->stats.insn[write ? V86_OUTS : V86_INS]++;
        break;
    }
    case 0x0F: {
        uint8_t code[2];
        if (len + 2 > 15 || copyseg(v, f->tf.cs, f->tf.eip + len, code, 2, false)) goto fault;
        unsigned control = (code[1] >> 3) & 7;
        if ((code[0] != 0x20 && code[0] != 0x22) || control != 0) goto fault;
        uint32_t *reg = v86_gpr(f, code[1]);
        if (code[0] == 0x20) *reg = V86_GUEST_CR0;
        else if (*reg != V86_GUEST_CR0) goto fault;
        next = (uint16_t)(f->tf.eip + len + 2);
        break;
    }
    default: goto fault;
    }
    f->tf.eip = next;
    if (old_shadow && (!v->track_boundaries || next != instruction_ip || f->tf.cs != instruction_cs)) {
        v->shadow = false;
        f->tf.eflags &= ~V86_TF;
    }
    return rc;
fault:
    return v86_abort(v, f, -EFAULT);
}
