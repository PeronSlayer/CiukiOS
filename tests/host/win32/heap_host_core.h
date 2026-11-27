/* fx-q3cpu round 2: host model of the rest of the core the production heap
 * meets: a TEB/PEB per thread (W32_HOST_MODEL's w32_model_teb), the services
 * the production critical sections use (sdk/win32/ntdll/critical.c: thread id,
 * futex wait/wake on the owner word) and the page services the frozen previous
 * heap (heap_oracle.c) maps with, NTSTATUS to Win32 error mapping as
 * rtl.c does for the codes the heap raises, and RtlRaiseStatus that a test can
 * catch. Include once per program, after heap_host_vm.h.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef HEAP_HOST_CORE_H
#define HEAP_HOST_CORE_H
#include <linux/futex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <sys/syscall.h>
/* unistd.h is not included: its _SC_* names clash with ciuki/abi.h (shims.h). */
long syscall(long, ...);
#include <w32/ntdll.h>
#include <w32/shims.h>
_Thread_local struct w32_teb *w32_model_teb;
struct ciuki_w32_compat w32_shims;
static struct w32_peb host_peb;
static uint32_t host_tid(void *o) {
    (void)o;
    return (uint32_t)syscall(SYS_gettid);
}
static void host_wait(void *o, volatile uint32_t *p, uint32_t value) {
    (void)o;
    syscall(SYS_futex, (uint32_t *)p, FUTEX_WAIT_PRIVATE, value, 0, 0, 0);
}
static void host_wake(void *o, volatile uint32_t *p) {
    (void)o;
    syscall(SYS_futex, (uint32_t *)p, FUTEX_WAKE_PRIVATE, 0x7fffffff, 0, 0, 0);
}
static unsigned page_maps, page_unmaps;
static void *page_map(void *o, uint32_t n) {
    (void)o;
    uint32_t bytes = (n + 4095) & ~4095u;
    void *p = aligned_alloc(4096, bytes);
    if (p) {
        memset(p, 0, bytes);
        __atomic_add_fetch(&page_maps, 1, __ATOMIC_RELAXED);
    }
    return p;
}
static void page_unmap(void *o, void *p, uint32_t n) {
    (void)o;
    (void)n;
    __atomic_add_fetch(&page_unmaps, 1, __ATOMIC_RELAXED);
    free(p);
}
static const struct w32_services host_services = {
    .alloc = page_map, .free = page_unmap, .thread_id = host_tid, .wait_word = host_wait, .wake_word = host_wake};
const struct w32_services *w32_get_services(void) { return &host_services; }
const struct w32_services *oracle_get_services(void) { return &host_services; }
/* rtl.c's mapping for the statuses the heap reports. */
ULONG W32API RtlNtStatusToDosError(NTSTATUS s) {
    switch ((uint32_t)s) {
    case 0: return 0;
    case 0xc0000017u: return 8;
    case 0xc000000du: return 87;
    case 0xc0000008u: return 6;
    case 0x8000001au: return 259;
    default: return 317;
    }
}
static _Thread_local jmp_buf *raise_target;
static _Thread_local NTSTATUS raised;
void W32API RtlRaiseStatus(NTSTATUS s) {
    raised = s;
    if (raise_target)
        longjmp(*raise_target, 1);
    printf("FAIL unexpected raise %lx\n", (unsigned long)s);
    exit(1);
}
/* fx-q3cpu round 3: the i386 SList pop's page-fault frame (ntdll/seh_try.c)
 * unwinds with the core's RtlUnwind. These heap models raise no access
 * violation, so it is never called here; seh_try_test.c runs the real one
 * (ntdll/exception.c). */
NTSTATUS w32_unwind(struct w32_seh *target, struct w32_exception *r, struct w32_context *c) {
    (void)target; (void)r; (void)c;
    printf("FAIL unexpected unwind\n");
    exit(1);
}
/* The calling thread's TEB (zeroed, as the kernel maps it). */
static inline void host_thread_begin(void) {
    struct w32_teb *teb = calloc(1, sizeof(*teb));
    if (!teb)
        abort();
    teb->ProcessEnvironmentBlock = &host_peb;
    teb->ClientId.UniqueThread = (void *)(uintptr_t)host_tid(0);
    w32_model_teb = teb;
}
static inline void host_thread_end(void) {
    free(w32_model_teb);
    w32_model_teb = 0;
}
#endif
