/* Dedicated Windows delivery: no native signal-handler state.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
#include <ciuki/signal.h>
#include <ciuki/cpustat.h>
struct w32_frame {
    uint32_t return_address, exception_address, context_address;
    struct ciuki_w32_exception exception;
    struct ciuki_w32_context context;
};
static __attribute__((noreturn)) void crash(struct proc_thread *t, struct trap_frame *tf, uint32_t status)
{
    t->task->fault_vector = tf->vector; t->task->fault_err = tf->err;
    t->task->fault_eip = tf->eip;
    t->process->fault_vector = tf->vector; t->process->fault_error = tf->err;
    t->process->fault_eip = tf->eip; t->process->fault_address = t->task->fault_cr2;
    struct ciuki_w32_context context;w32_context_capture(&context,tf);
    fpu_w32_export(t->task,&context); /* fx-hlnew: the record's f= field */
    w32_crash_capture(t,&context,status,t->process->name,t->process->w32_image);
    proc_stop(t->process, (int)status, 0);
    task_exit((int)status);
}
void w32_deliver(struct proc_thread *t, struct trap_frame *tf, const struct ciuki_w32_exception *exc,
                 const struct ciuki_w32_context *ctx)
{
    struct process *p = t->process;
    uint64_t start = cpu_path_clock ? cpu_path_clock() : 0;
    if(p->w32&&p->w32->secdrv)w32_trace_trap(t,exc,ctx);
    if (!p->w32_dispatcher || !ua_range(p->memory, p->w32_dispatcher, 1, PROT_READ | PROT_EXEC))
        crash(t, tf, exc->code);
    uint32_t sp = tf->user_esp >= sizeof(struct w32_frame) ?
        (tf->user_esp - sizeof(struct w32_frame)) & ~15u : 0;
    /* Stack probing may need several guard transitions for a large frame.
     * fx-exitq3: a frame that starts inside the guard page needs it too; the
     * old test (sp <= guard) sent every such delivery to the emergency stack,
     * where the next nested exception was fatal. Windows grows the stack for
     * the exception frame (the guard page is committed and moved down). */
    bool writable;
    while (!(writable = ua_range(p->memory, sp, sizeof(struct w32_frame), PROT_READ | PROT_WRITE)) &&
           t->stack_guard && sp >= t->stack_base + 2 * PAGE_SIZE && sp < t->stack_guard + PAGE_SIZE &&
           tf->user_esp <= t->stack_base + t->stack_bytes) {
        bool retry;
        if (w32_guard_fault(t, t->stack_guard, &retry) || !retry) break;
    }
    /* A failed next-guard commit can leave this page writable. */
    if (!writable)
        writable = ua_range(p->memory, sp, sizeof(struct w32_frame), PROT_READ | PROT_WRITE);
    bool emergency = exc->code == W32_EXCEPTION_STACK || !writable;
    if (emergency) {
        for (struct w32_delivery *d = t->w32_delivery; d; d = d->next)
            if (d->emergency) crash(t, tf, W32_EXCEPTION_STACK);
        sp = (t->emergency + 2 * PAGE_SIZE - sizeof(struct w32_frame)) & ~15u;
        if (!t->emergency || !ua_range(p->memory, sp, sizeof(struct w32_frame), PROT_READ | PROT_WRITE))
            crash(t, tf, W32_EXCEPTION_STACK);
    }
    struct w32_frame frame = {0};
    frame.exception = *exc; frame.context = *ctx;
    frame.exception_address = sp + offsetof(struct w32_frame, exception);
    frame.context_address = sp + offsetof(struct w32_frame, context);
    struct w32_delivery *d = t->w32_delivery ? kzalloc(sizeof(*d)) : &t->first_delivery;
    if (!d) crash(t, tf, W32_STATUS_NO_MEMORY);
    d->flags = exc->flags; d->emergency = emergency; d->next = t->w32_delivery;
    if (ua_write(p->memory, sp, &frame, sizeof(frame))) {
        if (d != &t->first_delivery) kfree(d);
        crash(t, tf, W32_EXCEPTION_STACK);
    }
    t->w32_delivery = d;
    /* Remove pending x87/SIMD faults before running the dispatcher. The saved
     * context retains them for the handler to inspect/repair before continue. */
    fpu_signal_reset(t->task);
    tf->eip = p->w32_dispatcher; tf->user_esp = sp;
    tf->eflags = 0x202; tf->fs = CIUKI_W32_FS_SELECTOR;
    tf->gs = tf->ds = tf->es = SEL_UDATA;
    w32_cpu_event(t, W32_CPU_SEH, start);
}

/* w32crash: NtRaiseException takes the CONTEXT's named parts over the live
 * state, sanitized (never refused). Out of line: the state stays off the
 * w32_syscall frame. */
__attribute__((noinline)) void w32_raise(struct proc_thread *t, struct trap_frame *tf,
                                         const struct ciuki_w32_exception *e, const struct ciuki_w32_context *user)
{
    struct ciuki_w32_context state;
    w32_context_capture(&state, tf); fpu_w32_export(t->task, &state);
    uint32_t zero_fcw = w32_context_apply(&state, user, g_cpu_fxsr, fpu_mxcsr_mask());
    if (zero_fcw) w32_fpu_context_note(t, 1, zero_fcw, state.eip); /* fx-hlnew round 2 */
    w32_protect_fault(t, UINT32_MAX, 0, e->code, e->address); /* fx-safedisc round 6 */
    w32_deliver(t, tf, e, &state);
}
bool w32_continue(struct proc_thread *t, struct trap_frame *tf, struct ciuki_w32_context *c)
{
    struct w32_delivery *d = t->w32_delivery;
    /* RtlUnwind/NtContinue may restore a context outside a CPU exception.
     * User ntdll enforces SEH dispositions/noncontinuability; the kernel
     * applies the parts the CONTEXT names over the live state and forces
     * selectors/EFLAGS/FPU reserved fields, including on a plain unwind
     * (w32crash: never a refusal, as Windows' NtContinue). */
    struct ciuki_w32_context state;
    w32_context_capture(&state, tf); fpu_w32_export(t->task, &state);
    uint32_t zero_fcw = w32_context_apply(&state, c, g_cpu_fxsr, fpu_mxcsr_mask());
    if (zero_fcw) w32_fpu_context_note(t, 0, zero_fcw, state.eip); /* fx-hlnew round 2 */
    if (d) {
        t->w32_delivery = d->next;
        if (d != &t->first_delivery) kfree(d);
    }
    fpu_w32_import(t->task, &state);
    w32_context_restore(tf, &state);
    return true;
}

/* fx-peimage: a page of a demand-paged image that cannot be read raises
 * STATUS_IN_PAGE_ERROR (ntstatus.h 0xC0000006), as on Windows NT when the
 * image's medium is gone or the paging read fails: information[0] read or
 * write, [1] the address, [2] the underlying status (Microsoft
 * EXCEPTION_RECORD): STATUS_NO_SUCH_DEVICE (0xC000000E) for a removed or
 * changed medium or a dismounted volume, STATUS_INSUFFICIENT_RESOURCES
 * (0xC000009A) without memory, else STATUS_IO_DEVICE_ERROR (0xC0000185). */
#define W32_EXCEPTION_IN_PAGE 0xC0000006u
bool w32_fault(struct trap_frame *tf, uint32_t address)
{
    struct proc_thread *t = proc_thread_for(g_current);
    if (!t || t->process->personality != PROC_WIN32) return false;
    uint32_t in_page = 0;
    if(tf->vector==14 && w32_view_contains(t->process->memory,address)){
        bool entered=t->in_syscall;t->in_syscall=true;
        int error=w32_view_access(t->process->memory,address,!!(tf->err&2));
        /* fx-peimage round 2: the paged image's disk is gone: "insert the
         * disk" (Retry/Cancel); Retry with the disk back reads the page. */
        while(error==-ENXIO && t->process->state==PROC_LIVE && w32_view_paged(t->process->memory,address) &&
              !w32_paged_media_prompt(t,address))
            error=w32_view_access(t->process->memory,address,!!(tf->err&2));
        t->in_syscall=entered;
        if(!error || t->process->state!=PROC_LIVE)return true;
        if (error != -EFAULT && w32_view_paged(t->process->memory, address))
            in_page = error == -ENXIO ? 0xC000000Eu : error == -ENOMEM ? 0xC000009Au : 0xC0000185u;
    }
    uint64_t gp_start = tf->vector == 13 && cpu_path_clock ? cpu_path_clock() : 0;
    unsigned debug_move = 0;
    struct ciuki_w32_context ctx;
    w32_context_capture(&ctx, tf); fpu_w32_export(t->task, &ctx);
    bool privileged = false, sysenter = false;
    unsigned gate = W32_GATE_NONE;
    struct ciuki_w32_exception breakpoint = {0};
    if (tf->vector == 13) {
        uint8_t code[15]; unsigned n = 0;
        /* One checked fetch on a resident page. At a boundary keep the
         * exact readable prefix, including the wraparound test. */
        const struct ua_extent *mapping = ua_find(t->process->memory, tf->eip);
        if (mapping && mapping->kind != UA_SHARED &&
            (tf->eip & (PAGE_SIZE-1)) <= PAGE_SIZE-sizeof(code) &&
            ua_range(t->process->memory, tf->eip, sizeof(code), PROT_READ)) {
            /* A failed resolution already failed at the first byte. Do
             * not retry it. Keep driver-owned mappings bytewise. */
            if (!ua_read(t->process->memory, code, tf->eip, sizeof(code))) n = sizeof(code);
        } else while (n < sizeof(code) && tf->eip + n >= tf->eip &&
                    ua_range(t->process->memory, tf->eip + n, 1, PROT_READ) &&
                    !ua_read(t->process->memory, &code[n], tf->eip + n, 1)) n++;
        if(w32_io_emulate(t,tf,code,n))return true;
        /* fx-safedisc round 7: NT's int 2Dh/2Eh (context.c w32_nt_gate). */
        uint32_t at = tf->eip;
        gate = w32_nt_gate(t->process->w32 && t->process->w32->nt_version, tf, code, n, &breakpoint);
        if (gate == W32_GATE_RESUME) { /* the record's code: the answer in EAX, 0 for a silent int 2Dh */
            w32_protect_fault(t, tf->vector, tf->err, ((tf->err >> 3) & 0xffu) == 0x2e ? tf->eax : 0, at);
            return true;
        }
        privileged = w32_privileged(code, n);
        sysenter = w32_sysenter(code, n);
        debug_move = w32_debug_move(code, n);
    }
    uint32_t mxcsr = 0;
    if (g_cpu_fxsr) memcpy(&mxcsr, ctx.extended + 24, 4);
    struct ciuki_w32_exception exc = { .code = w32_exception_code(tf->vector, privileged,
        (uint16_t)ctx.floating.control, (uint16_t)ctx.floating.status, mxcsr), .address = tf->eip };
    if (sysenter) exc.code = W32_EXCEPTION_ILLEGAL;
    if (gate == W32_GATE_BREAKPOINT) {
        exc = breakpoint;
        ctx.eip = exc.address;
    }
    if (tf->vector == 3 && exc.address) {
        exc.address--; /* resume context remains post INT3 */
        /* fx-safedisc round 7 (lead): an NT-version process gets NT's
         * context. KiDebugHandler backs Context.Eip up to the int3 byte
         * (ReactOS ntoskrnl/ke/i386/traphdlr.c; Wine signal_i386.c does
         * the same), so a handler written for NT that adds 1 to Eip
         * resumes after the int3, not one byte later. Windows 98
         * processes keep the post-int3 context (contract, pending
         * comparison). */
        /* fx-safedisc round 8: and NT's three parameters, NumberParameters 3
         * and {BREAKPOINT_BREAK (0), ECX, EDX} (WRK base/ntos/ke/i386/trap.asm
         * _KiTrap03: "mov esi, ecx ; ExceptionInfo 2 / mov edi, edx ;
         * ExceptionInfo 3", CommonDispatchException). NT's ECX there is the
         * KTHREAD address ENTER_TRAP loads (kimacro.inc); a user process gets
         * its own ECX, never a kernel address. Windows 98 keeps none. */
        if (t->process->w32 && t->process->w32->nt_version) {
            ctx.eip = exc.address;
            exc.count = 3;
            exc.information[0] = 0;
            exc.information[1] = tf->ecx;
            exc.information[2] = tf->edx;
        }
    }
    if (tf->vector == 14 && in_page) {
        exc.code = W32_EXCEPTION_IN_PAGE;
        exc.count = 3; exc.information[0] = !!(tf->err & 2); exc.information[1] = address;
        exc.information[2] = in_page;
        t->task->fault_cr2 = address;
        klog("[win32] in-page pid=%u tid=%u address=%08x status=%08x", t->process->pid, t->tid, address, in_page);
    } else if (tf->vector == 14) {
        bool retry;
        exc.code = w32_guard_fault(t, address, &retry);
        if (retry) return true;
        exc.count = 2; exc.information[0] = !!(tf->err & 2); exc.information[1] = address;
        t->task->fault_cr2 = address;
    } else if (exc.code == W32_STATUS_ACCESS_VIOLATION) {
        exc.count = 2; exc.information[1] = UINT32_MAX;
    }
    w32_protect_fault(t, tf->vector, tf->err, exc.code, exc.address); /* fx-safedisc round 6 */
    w32_deliver(t, tf, &exc, &ctx);
    if (debug_move) w32_cpu_event(t, debug_move == 1 ? W32_CPU_DR_READ : W32_CPU_DR_WRITE, gp_start);
    return true;
}
