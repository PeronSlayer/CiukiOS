/* Integer-only i386 Windows exception contexts and fault classification.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/win32.h>
/* User-modifiable EFLAGS: arithmetic flags, TF, DF, AC and ID (Windows
 * EFLAGS_USER_SANITIZE 0x3f4dd7 without the bits this kernel owns: IOPL,
 * NT, RF, VM, VIF and VIP). IF and bit 1 are forced on. */
#define W32_FLAGS 0x00240dd5u
void w32_context_capture(struct ciuki_w32_context *c, const struct trap_frame *tf)
{
    memset(c, 0, sizeof(*c));
    c->flags = W32_CONTEXT_FULL | W32_CONTEXT_FLOAT;
    c->gs = tf->gs; c->fs = tf->fs; c->es = tf->es; c->ds = tf->ds;
    c->edi = tf->edi; c->esi = tf->esi; c->ebx = tf->ebx; c->edx = tf->edx;
    c->ecx = tf->ecx; c->eax = tf->eax; c->ebp = tf->ebp; c->eip = tf->eip;
    c->cs = tf->cs; c->eflags = (tf->eflags & W32_FLAGS) | 0x202;
    c->esp = tf->user_esp; c->ss = tf->user_ss;
}
void w32_context_restore(struct trap_frame *tf, const struct ciuki_w32_context *c)
{
    tf->gs = c->gs; tf->fs = c->fs; tf->es = c->es; tf->ds = c->ds;
    tf->edi = c->edi; tf->esi = c->esi; tf->ebx = c->ebx; tf->edx = c->edx;
    tf->ecx = c->ecx; tf->eax = c->eax; tf->ebp = c->ebp; tf->eip = c->eip;
    tf->cs = c->cs; tf->eflags = c->eflags; tf->user_esp = c->esp; tf->user_ss = c->ss;
}
/* w32crash: NtContinue / NtRaiseException / NtSetContextThread semantics
 * (Wine 10.0 dlls/ntdll/unix/signal_i386.c NtSetContextThread): only the
 * parts ContextFlags names are taken from the caller's CONTEXT, each part
 * needs the CONTEXT_i386 bit, and the debug registers are loaded only with
 * CONTEXT_DEBUG_REGISTERS, which this kernel does not support for Win32
 * threads (they stay zero). RtlCaptureContext fills only the parts its
 * flags name, so the other fields of a CONTEXT are whatever the stack held:
 * reading them made every continue after a deep call fail (trial upd12f,
 * code c000000d at ntdll's continue call). DST holds the current state.
 *
 * fx-hlnew round 2, floating point (trial upd12o: c000008f in two programs,
 * the x87 precision mask clear in their threads). Windows' order
 * (KeContextToKframes, ReactOS ntoskrnl/ke/i386/context.c, the NT 4/2000
 * design): CONTEXT_EXTENDED_REGISTERS first, then CONTEXT_FLOATING_POINT
 * converted into the FXSAVE area's x87 part, MXCSR and XMM untouched. So a
 * handler's FloatSave change (for instance the control word an FP-fault
 * handler masks before EXCEPTION_CONTINUE_EXECUTION) is what the thread
 * resumes with, and an RtlUnwind/RtlRaiseException CONTEXT (FLOAT only, our
 * RtlCaptureContext's FNSAVE) keeps the thread's MXCSR and XMM registers;
 * this kernel used to load the extended image over FloatSave and to rebuild
 * MXCSR/XMM from the initial image for a FLOAT-only CONTEXT.
 * A part whose control word is 0 was never captured: FNSTCW/FNSAVE/FXSAVE
 * store bit 6 of the x87 control word as 1 (Intel SDM Vol. 1 8.1.5, reserved;
 * the initial word is 037F), so FCW 0 is memory nobody filled (a CONTEXT
 * whose flags name the FPU over an unfilled FloatSave or ExtendedRegisters).
 * Loading it gave FCW 0040 after sanitizing: every exception unmasked, the
 * PM-clear state of the trial. Such a part is not taken (the thread keeps its
 * own state, which Windows initialised masked); the result's bits
 * W32_CONTEXT_FP_UNFILLED_* name it for the caller's record. */
static uint16_t ctx_u16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1] << 8); }
static void ctx_put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
void w32_float_to_extended(uint8_t *a, const struct ciuki_w32_float *f)
{
    /* Intel SDM Vol. 2A FXSAVE layout; ReactOS KeContextToKframes FNSAVE ->
     * FXSAVE conversion: full tag word to the abridged one (a register is
     * non-empty unless its tag is 11b), ErrorSelector's high word is FOP,
     * the 80-bit registers in logical order with zeroed padding. */
    ctx_put16(a, f->control); ctx_put16(a + 2, f->status);
    uint8_t abridged = 0;
    for (unsigned i = 0; i < 8; i++) if (((f->tag >> (2 * i)) & 3) != 3) abridged |= (uint8_t)(1u << i);
    a[4] = abridged; a[5] = 0;
    ctx_put16(a + 6, (f->error_selector >> 16) & 0x7ff);
    memcpy(a + 8, &f->error_offset, 4); ctx_put16(a + 12, f->error_selector); a[14] = a[15] = 0;
    memcpy(a + 16, &f->data_offset, 4); ctx_put16(a + 20, f->data_selector); a[22] = a[23] = 0;
    for (unsigned i = 0; i < 8; i++) {
        memcpy(a + 32 + i * 16, f->registers + i * 10, 10);
        memset(a + 32 + i * 16 + 10, 0, 6);
    }
}
uint32_t w32_context_merge(struct ciuki_w32_context *dst, const struct ciuki_w32_context *src, uint32_t f)
{
    uint32_t unfilled = 0;
    if (!(f & 0x10000u)) f = 0;
    if (f & 1) {
        dst->ebp = src->ebp; dst->eip = src->eip; dst->cs = src->cs;
        dst->eflags = src->eflags; dst->esp = src->esp; dst->ss = src->ss;
    }
    if (f & 2) {
        dst->edi = src->edi; dst->esi = src->esi; dst->ebx = src->ebx;
        dst->edx = src->edx; dst->ecx = src->ecx; dst->eax = src->eax;
    }
    if (f & 4) { dst->gs = src->gs; dst->fs = src->fs; dst->es = src->es; dst->ds = src->ds; }
    if (f & 0x20) {
        if (!ctx_u16(src->extended)) unfilled |= W32_CONTEXT_FP_UNFILLED_EXTENDED;
        else if (dst->flags & 0x20) memcpy(dst->extended, src->extended, 512);
    }
    if (f & 8) {
        if (!(src->floating.control & 0xffffu)) unfilled |= W32_CONTEXT_FP_UNFILLED_FLOAT;
        else {
            dst->floating = src->floating;
            /* With an FXSAVE image (FXSR) the x87 part is converted into it;
             * without one the legacy image is the state to load. */
            if (dst->flags & 0x20) w32_float_to_extended(dst->extended, &src->floating);
        }
    }
    memset(dst->debug, 0, sizeof(dst->debug));
    return unfilled;
}
/* The kernel owns the selectors (flat Win32 model), the system EFLAGS bits
 * and the reserved x87/SSE fields: it forces them, as Windows sanitizes a
 * user CONTEXT (SANITIZE_FLAGS / segment RPL) instead of refusing it. EIP
 * and ESP are not checked: a bad address faults in ring 3 when the thread
 * runs and is delivered as an access violation, as on Windows (Windows 98
 * has no no-execute bit, so heap code is a valid continuation). */
void w32_context_sanitize(struct ciuki_w32_context *c, bool extended, uint32_t mask)
{
    c->flags = W32_CONTEXT_FULL | W32_CONTEXT_FLOAT | (extended && (c->flags & 0x20) ? W32_CONTEXT_EXTENDED : 0);
    c->cs = SEL_UCODE; c->ss = c->ds = c->es = c->gs = SEL_UDATA; c->fs = CIUKI_W32_FS_SELECTOR;
    c->eflags = (c->eflags & W32_FLAGS) | 0x202;
    memset(c->debug, 0, sizeof(c->debug));
    /* Sanitize x87 control/reserved fields; no CR0/segment/debug authority. */
    c->floating.control = (c->floating.control & 0x1f3f) | 0x40;
    c->floating.status &= 0xffff; c->floating.tag &= 0xffff;
    c->floating.error_selector &= 0x07ff0000; c->floating.data_selector = 0; c->floating.cr0_npx = 0;
    if (c->flags & 0x20) {
        uint8_t *a = c->extended;
        uint16_t cw; memcpy(&cw, a, 2); cw = (cw & 0x1f3f) | 0x40; memcpy(a, &cw, 2);
        a[5] = 0; a[7] &= 7;
        a[12] = a[13] = a[14] = a[15] = 0;
        a[20] = a[21] = a[22] = a[23] = 0;
        uint32_t mxcsr; memcpy(&mxcsr, a + 24, 4); mxcsr &= mask ? mask : 0xffbf;
        memcpy(a + 24, &mxcsr, 4); memset(a + 28, 0, 4);
        for (unsigned i = 0; i < 8; i++) memset(a + 32 + i * 16 + 10, 0, 6);
        memset(a + 288, 0, 224);
    } else memset(c->extended, 0, 512);
}
/* The thread's state after a continue/raise/set: CURRENT (the live state)
 * with the parts of USER that its flags name, sanitized. */
uint32_t w32_context_apply(struct ciuki_w32_context *current, const struct ciuki_w32_context *user,
                           bool extended, uint32_t mask)
{
    uint32_t unfilled = w32_context_merge(current, user, user->flags);
    w32_context_sanitize(current, extended, mask);
    return unfilled;
}

static unsigned skip_prefix(const uint8_t *code, unsigned bytes)
{
    unsigned i = 0;
    while (i < bytes && i < 15 && (code[i] == 0x66 || code[i] == 0x67 || code[i] == 0xf2 ||
        code[i] == 0xf3 || code[i] == 0x2e || code[i] == 0x36 || code[i] == 0x3e ||
        code[i] == 0x26 || code[i] == 0x64 || code[i] == 0x65)) i++;
    return i;
}
bool w32_sysenter(const uint8_t *code, unsigned bytes)
{
    unsigned i = skip_prefix(code, bytes);
    return i < 14 && i + 1 < bytes && code[i] == 0x0f && code[i + 1] == 0x34;
}
bool w32_privileged(const uint8_t *code, unsigned bytes)
{
    unsigned i = skip_prefix(code, bytes);
    if (i >= bytes || i == 15) return false;
    uint8_t op = code[i++];
    if (op == 0xfa || op == 0xfb || op == 0xf4 || (op >= 0xe4 && op <= 0xe7) ||
        (op >= 0xec && op <= 0xef) || (op >= 0x6c && op <= 0x6f)) return true;
    return op == 0x0f && i < bytes && (code[i] == 0x20 || code[i] == 0x21 || code[i] == 0x22 || code[i] == 0x23);
}
uint32_t w32_exception_code(uint32_t v, bool privileged, uint16_t control, uint16_t status, uint32_t mxcsr)
{
    switch (v) {
    case 0: return W32_EXCEPTION_DIVIDE;
    case 1: return W32_EXCEPTION_SINGLE_STEP;
    case 3: return W32_EXCEPTION_BREAKPOINT;
    case 4: return W32_EXCEPTION_OVERFLOW;
    case 5: return W32_EXCEPTION_BOUNDS;
    case 6: return W32_EXCEPTION_ILLEGAL;
    case 13: return privileged ? W32_EXCEPTION_PRIVILEGED : W32_STATUS_ACCESS_VIOLATION;
    case 16: {
        unsigned faults = status & ~control & 63;
        if ((faults & 1) && (status & 0x40)) return 0xc0000092; /* stack check */
        static const uint32_t codes[6] = {0xc0000090,0xc000008d,0xc000008e,0xc0000091,0xc0000093,0xc000008f};
        for (unsigned i = 0; i < 6; i++) if (faults & (1u << i)) return codes[i];
        return 0xc0000090;
    }
    case 17: return W32_EXCEPTION_ALIGNMENT;
    case 19: {
        unsigned faults = (mxcsr & 63) & ~((mxcsr >> 7) & 63);
        return faults ? W32_EXCEPTION_SSE : 0xc00002b5;
    }
    default: return W32_STATUS_ACCESS_VIOLATION;
    }
}
