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
    int last_vector, last_status, last_error;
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

#ifdef CIUKI_VOODOO_OWNER_H
/* drivers/video/voodoo/driver.c voodoo_user_fault and trap_operand. */
struct user_trap_host_voodoo { struct voodoo_owner *o; uint32_t session; };
static inline int user_trap_host_voodoo_operand(void *ctx, uint32_t offset, unsigned bytes, bool store, uint32_t *value)
{
    struct user_trap_host_voodoo *t = ctx;
    return voodoo_owner_lfb_operand(t->o, t->session, offset, bytes, store, value);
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
