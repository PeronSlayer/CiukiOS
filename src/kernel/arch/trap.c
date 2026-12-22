/* Trap dispatcher: exceptions, PIC IRQs with dispatcher-owned EOI and
 * spurious IRQ7/15 handling, syscalls (docs/design/device-firmware-ownership.md,
 * docs/design/execution-abi.md).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/arch.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/timing.h>
#include <ciuki/signal.h>
#include <ciuki/biosvm.h>
#include <ciuki/cpustat.h>
#include <ciuki/registry.h>
#include <ciuki/user_trap.h>
extern bool dosvm_trap(struct trap_frame *) __attribute__((weak));
extern bool dosvm_trap_fast(struct trap_frame *) __attribute__((weak));
extern void dosvm_vme_enter(struct trap_frame *) __attribute__((weak));
extern void dosvm_perf_enter(void) __attribute__((weak));
extern bool dosvm_client(const struct task *) __attribute__((weak));
extern void entropy_irq(unsigned) __attribute__((weak));
extern bool ndis_execution_exception(struct trap_frame *) __attribute__((weak));
extern void ndis_execution_timer(struct trap_frame *) __attribute__((weak));
extern void ndis_execution_irq_enter(void) __attribute__((weak));
extern void ndis_execution_irq_leave(void) __attribute__((weak));
extern bool ndis_user_trap(struct trap_frame *) __attribute__((weak));
extern bool ndis_system_vm_native_trap(struct trap_frame *) __attribute__((weak));
extern void ndis_user_timer(void) __attribute__((weak));
extern bool linuxdrm_native_kernel_exception(struct trap_frame *) __attribute__((weak));
extern void linuxdrm_native_kernel_irq_enter(void) __attribute__((weak));
extern void linuxdrm_native_kernel_irq_leave(void) __attribute__((weak));

extern char copy_user_fault_start[], copy_user_fault_end[], copy_user_fixup[];

extern bool w32_fault(struct trap_frame *, uint32_t) __attribute__((weak));
extern bool w32_loader_read_trap(struct proc_thread *, struct trap_frame *, uint32_t) __attribute__((weak));
/* f5-19b P1 (proc/win32/win16.c): a ring-3 trap of a thread running 16-bit
 * code inside RUN, or an LDT CS outside RUN; and the frame re-check before
 * every return to a 16-bit frame (a stale selector ends RUN, never a kernel
 * #GP/#NP on IRET). */
extern bool w32_win16_trap(struct trap_frame *, uint32_t) __attribute__((weak));
extern void w32_win16_resume(struct trap_frame *) __attribute__((weak));
static inline void user_return(struct trap_frame *tf)
{
    if (g_current && g_current->w16_run && w32_win16_resume) w32_win16_resume(tf);
    cpu_user_return();
}
struct expected_fault g_expect;
volatile uint32_t g_spurious_irq7, g_spurious_irq15;
static irq_handler_t irq_handlers[16];

void irq_set_handler(unsigned irq, irq_handler_t h)
{
    if (irq < 16)
        irq_handlers[irq] = h;
}
bool irq_handler_present(unsigned irq) { return irq < 16 && irq_handlers[irq]; }

static void pic_eoi(unsigned irq)
{
    if (irq >= 8)
        outb(0xA0, 0x60 | (irq - 8));   /* specific EOI on the slave */
    outb(0x20, 0x60 | (irq >= 8 ? 2 : irq));
}

static uint8_t pic_isr(uint16_t cmd)
{
    outb(cmd, 0x0B);
    return inb(cmd);
}

static void handle_irq(struct trap_frame *tf)
{
    static const char *const sections[16] = {
        "irq0", "irq1", "irq2", "irq3", "irq4", "irq5", "irq6", "irq7",
        "irq8", "irq9", "irq10", "irq11", "irq12", "irq13", "irq14", "irq15"
    };
    unsigned irq = tf->vector - 0x20;
    if (ndis_execution_irq_enter) ndis_execution_irq_enter();
    if (linuxdrm_native_kernel_irq_enter) linuxdrm_native_kernel_irq_enter();
    if (ledger_irq_context) ledger_irq_context(true);
    if (crit_label) crit_label(sections[irq]);
    if (crit_owner) crit_owner(sections[irq], (uint32_t)(uintptr_t)irq_handlers[irq]);
    if (irq == 7 && !(pic_isr(0x20) & 0x80)) {
        g_spurious_irq7++;              /* spurious: no handler, no EOI */
        irq_chain_spurious(7);
        if (ledger_irq_context) ledger_irq_context(false);
        if (ndis_execution_irq_leave) ndis_execution_irq_leave();
        if (linuxdrm_native_kernel_irq_leave) linuxdrm_native_kernel_irq_leave();
        return;
    }
    if (irq == 15 && !(pic_isr(0xA0) & 0x80)) {
        g_spurious_irq15++;
        irq_chain_spurious(15);
        outb(0x20, 0x62);               /* acknowledge the master cascade only */
        if (ledger_irq_context) ledger_irq_context(false);
        if (ndis_execution_irq_leave) ndis_execution_irq_leave();
        if (linuxdrm_native_kernel_irq_leave) linuxdrm_native_kernel_irq_leave();
        return;
    }
    if (entropy_irq) entropy_irq(irq);
    biosvm_account_irq(irq, false, irq_handlers[irq] != 0);
    /* f1-94: the section label/owner name the vector and handler; these
     * marks split handler time from dispatch, EOI and accounting. */
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_IRQ_HANDLER);
    if (irq_handlers[irq])
        irq_handlers[irq](tf);
    else
        (void)irq_probe_fired(irq);     /* fx-cardbus: autoprobe, line masked before the EOI */
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_IRQ_EOI);
    pic_eoi(irq);
    biosvm_account_irq(irq, true, irq_handlers[irq] != 0);
    if (ledger_irq_context) ledger_irq_context(false);
    if (ndis_execution_irq_leave) ndis_execution_irq_leave();
    if (linuxdrm_native_kernel_irq_leave) linuxdrm_native_kernel_irq_leave();
    if (irq==0 && ndis_user_timer) ndis_user_timer(); /* all hosts, after EOI */
}

static bool try_expected(struct trap_frame *tf)
{
    if (tf->vector == 14 && tf->eip >= (uint32_t)copy_user_fault_start &&
        tf->eip < (uint32_t)copy_user_fault_end) {
        tf->eip = (uint32_t)copy_user_fixup;
        return true;
    }
    if (!g_expect.armed || tf->vector != g_expect.vector)
        return false;
    if (tf->eip < g_expect.eip_start || tf->eip >= g_expect.eip_end)
        return false;
    uint32_t cr2 = read_cr2();
    if (tf->vector == 14 && g_expect.addr && cr2 != g_expect.addr)
        return false;
    g_expect.hit = true;
    g_expect.got_err = tf->err;
    g_expect.got_eip = tf->eip;
    g_expect.got_cr2 = cr2;
    g_expect.armed = false;
    tf->eip = g_expect.resume_eip;
    return true;
}

bool display_addin_user_fault(struct proc_thread *, struct trap_frame *, uint32_t *, struct user_trap_page *)
    __attribute__((weak)); /* ciuki/display_addin.h */
int display_addin_user_step(struct proc_thread *, struct trap_frame *, uint32_t *, struct user_trap_page *)
    __attribute__((weak));
void trap_dispatch(struct trap_frame *tf)
{
    /* Recover before the pinned-context assertion/fatal exception path.
     * No registered foreign callback means this hook is inert. */
    if (ndis_execution_exception && ndis_execution_exception(tf)) return;
    if (linuxdrm_native_kernel_exception && linuxdrm_native_kernel_exception(tf)) return;
    /* Native VIF belongs to the CPU in V86 and guarded DPMI PM windows.
     * Import before fast paths and before physical IRQ dispatch. */
    if (((tf->eflags & V86_VM) || (tf->cs & 3) == 3) && dosvm_vme_enter) dosvm_vme_enter(tf);
    if (tf->vector==14 && ledger_assert_pinned_context) ledger_assert_pinned_context(true,tf->eip);
    /* Eligible DOS ports and PM flags/time/mouse calls retire at entry,
     * IF clear to IRET, without the per-exit task stamps. A false return
     * may hand an already retired instruction to the ordinary tail;
     * dosvm_trap consumes that handoff without emulating it again. */
    if (tf->vector == 13 && dosvm_trap_fast &&
        (!tf->err || tf->err == (0x21u << 3 | 2) || tf->err == (0x33u << 3 | 2) ||
         tf->err == (0x1Au << 3 | 2)) && /* fx-claude-exitcost: dosvm_trap_fast's own list */
        ((tf->eflags & V86_VM) || (tf->cs & 3) == 3) && dosvm_trap_fast(tf)) return;
    cpu_trap_enter(tf);
    /* F1: VM has CPL3 regardless of the low bits in real-mode CS.
     * Dispatch/EOI physical IRQs exactly once before firmware reflection.
     * Non-V86 frames retain the original F0 path below. */
    if (tf->eflags & V86_VM) {
        if (dosvm_perf_enter) dosvm_perf_enter();
        if (tf->vector >= 0x20 && tf->vector < 0x30) {
            crit_begin();
            if (crit_label) crit_label(tf->vector == 0x20 ? "irq_timer" : "irq_dispatch");
            if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_IRQ_ENTRY);
            uint64_t irq_start = cpu_irq_enter(tf);
            handle_irq(tf);
            cpu_irq_leave(irq_start);
            if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_IRQ_EXIT);
            crit_end();
        }
        if ((!ndis_system_vm_native_trap || !ndis_system_vm_native_trap(tf)) &&
            (!dosvm_trap || !dosvm_trap(tf))) biosvm_trap(tf);
        cpu_user_return();
        return;
    }
    bool from_user = (tf->cs & 3) == 3;
    /* Restore transient user permissions before an IRQ, syscall, scheduler
     * or pager can inspect this address space. A sampled #PF just retries. */
    if (from_user && g_current && g_current->w32_loader_reads && w32_loader_read_trap &&
        w32_loader_read_trap(proc_thread_for(g_current), tf, tf->vector == 14 ? read_cr2() : 0)) {
        user_return(tf);
        return;
    }
    if (from_user && ndis_user_trap && ndis_user_trap(tf)) {
        cpu_user_return();
        return;
    }
    /* f3-04: a DOS VM worker running a DPMI client at ring 3 (no VM flag).
     * Physical IRQs keep their single dispatch/EOI here; every other vector,
     * INT 80h included, belongs to the VM monitor and never reaches the
     * native syscall or signal paths (dos-dpmi-contract.md, execution-abi.md). */
    if (from_user && dosvm_client && dosvm_client(g_current)) {
        if (dosvm_perf_enter) dosvm_perf_enter();
        if (tf->vector >= 0x20 && tf->vector < 0x30) {
            crit_begin();
            if (crit_label) crit_label(tf->vector == 0x20 ? "irq_timer" : "irq_dispatch");
            if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_IRQ_ENTRY);
            uint64_t irq_start = cpu_irq_enter(tf);
            handle_irq(tf);
            cpu_irq_leave(irq_start);
            if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_IRQ_EXIT);
            crit_end();
        }
        dosvm_trap(tf);
        cpu_user_return();
        return;
    }
    /* f5-19b P1: 16-bit code of a Win16 host inside RUN (LDT CS). Physical
     * IRQs keep their single dispatch and the 16-bit code resumes; #NM goes
     * to the lazy FPU; a resolved page fault resumes; every other trap, INT
     * 80h included, ends RUN with an event for the flat caller. An LDT CS
     * outside RUN or a GDT CS inside RUN terminates the host by name. */
    if (from_user && w32_win16_trap && ((tf->cs & 4) || g_current->w16_run)) {
        if (tf->vector >= 0x20 && tf->vector < 0x30) {
            crit_begin();
            if (crit_label) crit_label(tf->vector == 0x20 ? "irq_timer" : "irq_dispatch");
            if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_IRQ_ENTRY);
            uint64_t irq_start = cpu_irq_enter(tf);
            handle_irq(tf);
            cpu_irq_leave(irq_start);
            if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_IRQ_EXIT);
            if (g_need_resched) schedule();
            crit_end();
        } else if (tf->vector == 7 && (tf->cs & 4) && g_current->w16_run) {
            fpu_handle_nm();
        } else {
            uint32_t cr2 = tf->vector == 14 ? read_cr2() : 0;
            sti();
            if (!w32_win16_trap(tf, cr2)) { cli(); goto native; }
            cli();
        }
        user_return(tf);
        return;
    }
native:
    if (tf->vector >= 0x20 && tf->vector < 0x30) {
        crit_begin();
        if (crit_label) crit_label(tf->vector == 0x20 ? "irq_timer" : "irq_dispatch");
        if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_IRQ_ENTRY);
        uint64_t irq_start = cpu_irq_enter(tf);
        handle_irq(tf);
        cpu_irq_leave(irq_start);
        if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_IRQ_EXIT);
        if (from_user && g_need_resched)
            schedule();               /* still inside the IF-disabled interval */
        crit_end();
        if (ndis_execution_timer) ndis_execution_timer(tf);
        if (from_user) user_return(tf);
        return;
    } else if (tf->vector == 0x80) {
        /* fx-tdfxfin Part 13 (review r1 finding 7): a system call from an
         * armed single-step copy (its code was rewritten) drops the step
         * and gives the program its own EFLAGS.TF back. */
        if (user_trap_step_window()) user_trap_step_drop(tf);
        sti();                          /* frame saved: interrupts may resume */
        if (!proc_signal_syscall(tf))
            syscall_dispatch(tf);
        cli();
    } else if (tf->vector == 7) {
        fpu_handle_nm();
    } else if (!from_user) {
        if (tf->vector == 1 && arch_debug_kernel_trap(tf))
            return;                     /* VM watchpoint touched by kernel code */
        if (!try_expected(tf))
            panic_frame(tf, "kernel_exception");
    } else {
        if (proc_thread_for(g_current)) {
            uint32_t cr2 = tf->vector == 14 ? read_cr2() : 0;
            sti();
            struct proc_thread *thread=proc_thread_for(g_current);
            bool saved_syscall=thread->in_syscall;
            thread->in_syscall=true; /* a sleeping pager must unwind on exit */
            int page=-EFAULT;
            bool addin=true;
            if (user_trap_step_window()) {
                /* fx-tdfxfin Part 12: the thread runs the copy of a trapped
                 * window's instruction (vm/user_trap.c). Its single step
                 * completes it (the add-in's window takes the stores); a
                 * page fault the address space resolves (the stack a far
                 * CALL pushes, a scratch page) resumes the copy; any other
                 * exception is the original instruction's, at its own EIP. */
                addin=false;
                if (tf->vector==1) {
                    /* Part 15 (review r3 finding 1): a page the completion
                     * needed and found not resident under the board's lock
                     * (the copy undone, tf the original instruction) is
                     * resolved here with the lock released, and the thread
                     * runs the instruction again; one that cannot be
                     * resolved is delivered at cr2 below */
                    struct user_trap_page resolve={0,0};
                    int done=display_addin_user_step?display_addin_user_step(thread,tf,&cr2,&resolve):0;
                    if (!done) done=user_trap_step_finish(thread->process->memory,tf,0,0,&cr2)?1:2;
                    if (done==1) page=0;
                    else if (tf->vector==14 && resolve.address &&
                             !ua_fault(thread->process->memory,resolve.address,resolve.err)) page=0;
                } else {
                    if (tf->vector==14) page=ua_fault(thread->process->memory,cr2,tf->err);
                    if (page) user_trap_step_cancel(tf,&cr2);
                }
            } else if (tf->vector==14) page=ua_fault(thread->process->memory,cr2,tf->err);
            /* fx-tdfxfin Part 11: a 3D add-in board's trapped window
             * (ciuki/user_trap.h) executes the instruction instead. Part 14
             * (review r2 finding 2): a page the instruction needs that was
             * not resident under the board's lock is resolved here, with
             * the lock released, as this fault path resolves its own
             * (ua_fault, then w32_fault below for a Win32 view page, at the
             * cr2 an ordinary operand names); the thread then resumes from
             * the frame and runs the instruction again (each retry is a new
             * ring-3 fault, so the kernel stays preemptible). */
            if (addin && page && tf->vector==14 && display_addin_user_fault) {
                struct user_trap_page resolve={0,0};
                if (display_addin_user_fault(thread,tf,&cr2,&resolve)) page=0;
                else if (tf->vector==14 && resolve.address &&
                         !ua_fault(thread->process->memory,resolve.address,resolve.err)) page=0;
            }
            thread->in_syscall=saved_syscall;
            if (thread->process->state==PROC_STOPPING) task_exit(thread->process->raw_exit);
            if (page && (!w32_fault || !w32_fault(tf, cr2))) proc_signal_fault(tf, cr2);
            cli();
            user_return(tf);
            return;
        }
        /* Ring-3 fault: terminate only the offending task. */
        struct task *t = g_current;
        t->fault_vector = tf->vector;
        t->fault_err = tf->err;
        t->fault_eip = tf->eip;
        t->fault_cr2 = tf->vector == 14 ? read_cr2() : 0;
        if (tf->vector == 16)           /* clear pending x87 state of the task */
            __asm__ volatile("fnclex");
        sti();
        task_exit(EXIT_FAULT_BASE + (int)tf->vector);
    }

    if (from_user && g_need_resched)
        schedule();
    if (from_user) user_return(tf);
}
