/* SPDX-License-Identifier: GPL-2.0-only
 * fx-tdfxfin Part 11: the host equivalent of the kernel's trapped-window
 * path (tests/host/user_trap_host.c): arch/trap.c's page fault, the
 * display add-in's user_fault hook and vm/user_trap.c's executor, for an
 * i386 test process whose window range is PROT_NONE. */
#ifndef CIUKI_HOST_USER_TRAP_H
#define CIUKI_HOST_USER_TRAP_H
#include <stdbool.h>
#include <stdint.h>
#include <ciuki/user_trap.h>

struct user_trap_host_stats {
    uint64_t faults;            /* SIGSEGV the resolver claimed */
    uint64_t resumed;           /* user_trap_execute returned true */
    uint64_t instructions, operands, extended;
    uint64_t stepped, completed, cancelled, debugs;   /* Part 12: copies armed, completed, cancelled; #DB delivered */
    uint32_t dr6;               /* the last raised #DB's DR6 */
    /* the frame of the last fault given up (fallback or default action):
     * EIP, ESP, the dword at ESP and the fault address */
    uint32_t fault_eip, fault_esp, fault_stack, fault_address;
    /* Part 13: the most window operands one executor call made; the given
     * up frame's error code and string registers */
    uint32_t max_operands, fault_err, fault_ecx, fault_esi, fault_edi;
    int last_vector, last_status, last_error;
    /* Part 14: pages resolved after the executor reported them not
     * resident (user_trap_result.resolve), the first and last of them, the
     * last one's error code and instruction, and repeated resolutions of
     * one page at one instruction (a wrong address would loop) */
    uint64_t resolutions;
    uint32_t first_resolved, resolved_address, resolved_err, resolved_eip, repeats;
    /* Part 15 (review r3 finding 1): of those, the pages the single-step
     * completion reported (the copy undone, the instruction run again) */
    uint64_t step_resolutions;
};
extern struct user_trap_host_stats user_trap_host_stats;
/* resolve: the window a fault address belongs to (true), as a driver's
 * user_fault hook decides. A fault no resolver claims, or one the executor
 * does not resume, prints the frame and takes the default action, unless
 * fallback is set: it then receives the vector (the processor's trap number
 * for a fault outside a window, 14 for an instruction not executed, or the
 * exception the executed instruction raised) and must not return (the
 * differential test compares it with the processor's own). */
typedef bool (*user_trap_host_resolve)(void *ctx, uint32_t address, struct user_trap_window *w);
void user_trap_host_install(user_trap_host_resolve resolve, void *ctx);
void user_trap_host_remove(void);
extern void (*user_trap_host_fallback)(int vector);
/* Part 12. A signal handler of the test cancels an armed copy before it
 * looks at the frame (true: it was armed; the frame is the original
 * instruction's). user_trap_host_debug receives a raised #DB (the frame
 * after the instruction, DR6), may change it as a SIGTRAP handler changes
 * its context, and the program resumes there. A test's
 * user_trap_host_return runs between user_trap_step_hide and _show on the
 * return to the copy (a signal handler or a context change there).
 * user_trap_host_dr7/dr: the data breakpoints arch_user_breakpoints
 * reports; user_trap_host_osxsave: CR4.OSXSAVE as reported (-1: the
 * host's). Native SIGTRAPs (perf breakpoints) go to the chained handler. */
#include <signal.h>
bool user_trap_host_cancel(void *ucontext);
extern void (*user_trap_host_debug)(struct trap_frame *tf, uint32_t dr6);
extern void (*user_trap_host_return)(struct trap_frame *tf);
extern uint32_t user_trap_host_dr7, user_trap_host_dr[4];
extern int user_trap_host_osxsave;
extern int user_trap_host_osfxsr;            /* Part 15: CR4.OSFXSR as reported (1: set) */
/* Part 13: a selector whose descriptor arch_user_segment reports not
 * present (0: none). */
extern uint16_t user_trap_host_absent;
uint32_t user_trap_host_scratch(void);
/* Part 14 (review r2 finding 2): mark [address, address + bytes) not
 * resident under the board's lock (cow false: a page never touched or
 * paged out, refused both ways; cow true: a copy-on-write page, stores
 * refused), as proc/uaddr.c resolve_page refuses under a preemption hold;
 * clear forgets every mark. The SIGSEGV handler resolves a reported page
 * and the instruction runs again (arch/trap.c). */
void user_trap_host_evict(uint32_t address, uint32_t bytes, bool cow);
void user_trap_host_evict_clear(void);
/* Part 15 (review r3 finding 1): mark [address, address + bytes) paged out
 * (reclaimed after use: a private page written to the swap), refused both
 * ways under the board's lock; resolving it for any access makes it
 * resident and writable (proc/uaddr.c resolve_page pages a swapped slot in
 * as a private frame). user_trap_host_step_hook runs at the single step's
 * SIGTRAP before the completion (arch/trap.c's #DB waiting for the board's
 * lock while the pager reclaims): a test marks the scratch or the stack
 * there; the hook is called once and then cleared. */
void user_trap_host_page_out(uint32_t address, uint32_t bytes);
extern void (*user_trap_host_step_hook)(const struct trap_frame *tf);
void user_trap_host_chain_trap(void (*fn)(int, siginfo_t *, void *));

#ifdef CIUKI_VOODOO_OWNER_H
/* drivers/video/voodoo/driver.c voodoo_user_fault and trap_operand (Part
 * 13: the retiring operand, voodoo_owner_trap_operand). */
struct user_trap_host_voodoo { struct voodoo_owner *o; uint32_t session; };
static inline int user_trap_host_voodoo_operand(void *ctx, uint32_t offset, unsigned bytes, bool store, uint32_t *value)
{
    struct user_trap_host_voodoo *t = ctx;
    return voodoo_owner_trap_operand(t->o, t->session, offset, bytes, store, value);
}
static inline bool user_trap_host_voodoo_resolve(void *ctx, uint32_t address, struct user_trap_window *w)
{
    struct user_trap_host_voodoo *t = ctx;
    uint32_t base;
    if (!voodoo_owner_trap_window(t->o, t->session, address, &base)) return false;
    *w = (struct user_trap_window){base, CM_VOODOO_LFB_TRAP_BYTES, t, user_trap_host_voodoo_operand};
    return true;
}
static inline void user_trap_host_voodoo(struct voodoo_owner *o, uint32_t session)
{
    static struct user_trap_host_voodoo target;
    target = (struct user_trap_host_voodoo){o, session};
    user_trap_host_install(user_trap_host_voodoo_resolve, &target);
}
#endif
#endif
