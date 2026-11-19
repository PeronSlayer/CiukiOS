/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include <w32/ntdll.h>
NTSTATUS W32API RtlInitializeCriticalSectionAndSpinCount(RTL_CRITICAL_SECTION *c, ULONG spin) {
    if (!c)
        return STATUS_INVALID_PARAMETER;
    w32_fill(c, 0, sizeof(*c));
    c->LockCount = -1;
    c->SpinCount = spin;
    return 0;
}
NTSTATUS W32API RtlInitializeCriticalSection(RTL_CRITICAL_SECTION *c) {
    return RtlInitializeCriticalSectionAndSpinCount(c, 0);
}
NTSTATUS W32API RtlDeleteCriticalSection(RTL_CRITICAL_SECTION *c) {
    if (!c || c->OwningThread)
        return STATUS_INVALID_PARAMETER;
    /* Free only a debug block InitializeCriticalSectionEx allocated; static
     * blocks (Wine's named sections) and (void *)-1 are not owned here. */
    RTL_CRITICAL_SECTION_DEBUG *debug = c->DebugInfo;
    struct w32_teb *teb = NtCurrentTeb();
    if (debug && debug != (void *)~(uintptr_t)0 && debug->CreatorBackTraceIndex == W32_CS_DEBUG_OWNED &&
        debug->CriticalSection == c && teb && teb->ProcessEnvironmentBlock &&
        teb->ProcessEnvironmentBlock->ProcessHeap)
        RtlFreeHeap(teb->ProcessEnvironmentBlock->ProcessHeap, 0, debug);
    return RtlInitializeCriticalSection(c);
}
BOOLEAN W32API RtlTryEnterCriticalSection(RTL_CRITICAL_SECTION *c) {
    const struct w32_services *s = w32_get_services();
    if (!c || !s || !s->thread_id)
        return 0;
    ULONG tid = s->thread_id(s->opaque), expected = 0;
    if (__atomic_load_n(&c->OwningThread, __ATOMIC_RELAXED) == tid ||
        __atomic_compare_exchange_n(&c->OwningThread, &expected, tid, 0, __ATOMIC_ACQUIRE,
                                    __ATOMIC_RELAXED)) {
        __atomic_add_fetch(&c->LockCount, 1, __ATOMIC_RELAXED);
        c->RecursionCount++;
        return 1;
    }
    return 0;
}
BOOLEAN W32API RtlIsCriticalSectionLockedByThread(RTL_CRITICAL_SECTION *c) {
    const struct w32_services *s = w32_get_services();
    return c && s && s->thread_id &&
        __atomic_load_n(&c->OwningThread, __ATOMIC_ACQUIRE) == s->thread_id(s->opaque) &&
        c->RecursionCount > 0;
}
/* fx-exitproc: the thread running ExitProcess's DLL_PROCESS_DETACH, set
 * after the kernel terminated every other thread (CiukiProcessExit). */
static volatile ULONG exit_thread;
void w32_process_exit_begin(uint32_t tid) {
    __atomic_store_n(&exit_thread, tid, __ATOMIC_RELEASE);
}
int w32_process_exit_current(void) {
    ULONG tid = __atomic_load_n(&exit_thread, __ATOMIC_ACQUIRE);
    const struct w32_services *s = w32_get_services();
    return tid && s && s->thread_id && s->thread_id(s->opaque) == tid;
}
/* Windows XP+ export (Wine 10.0 dlls/ntdll/loader.c): process detach began. */
BOOLEAN W32API RtlDllShutdownInProgress(void) {
    return __atomic_load_n(&exit_thread, __ATOMIC_ACQUIRE) != 0;
}
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *c) {
    const struct w32_services *s = w32_get_services();
    if (!c || !s || !s->thread_id)
        return STATUS_INVALID_PARAMETER;
    if (RtlTryEnterCriticalSection(c))
        return 0;
    if (!s->wait_word || !s->wake_word)
        return STATUS_NOT_IMPLEMENTED;
    __atomic_add_fetch(&c->LockCount, 1, __ATOMIC_SEQ_CST);
    ULONG tid = s->thread_id(s->opaque);
    for (;;) {
        ULONG owner = 0;
        if (__atomic_compare_exchange_n(&c->OwningThread, &owner, tid, 0, __ATOMIC_ACQUIRE,
                                        __ATOMIC_RELAXED))
            break;
        /* fx-exitproc: during process detach the owner is a terminated
         * thread. Windows XP lets the detaching thread in ("open season on
         * critical sections", Raymond Chen, 2007-05-03 and 2010-01-22);
         * Wine 10.0 RtlpWaitForCriticalSection does not block while
         * RtlDllShutdownInProgress. Waiting would hang the exit forever. */
        if (owner != tid && w32_process_exit_current() &&
            __atomic_compare_exchange_n(&c->OwningThread, &owner, tid, 0, __ATOMIC_ACQUIRE,
                                        __ATOMIC_RELAXED))
            break;
        s->wait_word(s->opaque, &c->OwningThread, owner);
    }
    c->RecursionCount = 1;
    return 0;
}
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *c) {
    const struct w32_services *s = w32_get_services();
    /* fx-inst-engines: no owner check. Windows' retail RtlLeaveCriticalSection and Wine 10.0
     * (dlls/ntdll/sync.c, RtlLeaveCriticalSection: no OwningThread comparison) release a section
     * whichever thread calls: NSIS 2.0's threaded LZMA decoder hands one section back and forth
     * between its decoder and its extractor thread as a binary semaphore, and every one of its
     * installs waited for ever on the first Enter when this returned STATUS_INVALID_PARAMETER. */
    if (!c || !s || c->RecursionCount <= 0)
        return STATUS_INVALID_PARAMETER;
    __atomic_sub_fetch(&c->LockCount, 1, __ATOMIC_SEQ_CST);
    if (!--c->RecursionCount) {
        /* fx-q3mesa: wake only when a waiter is counted, as Windows signals
         * the section's event only when LockCount shows waiters. LockCount
         * is -1 plus the owner's entries plus the waiters; a waiter adds
         * itself before its owner CAS and its sleep on the old owner. The
         * owner store and this load are sequentially consistent (XCHG): a
         * waiter counted after the load sees OwningThread 0 and does not
         * sleep, one counted before it is woken. An unconditional wake made
         * every LeaveCriticalSection an int 0x80. A new holder counted
         * meanwhile costs one spurious wake. */
        __atomic_exchange_n(&c->OwningThread, 0, __ATOMIC_SEQ_CST);
        if (s->wake_word && __atomic_load_n(&c->LockCount, __ATOMIC_SEQ_CST) >= 0)
            s->wake_word(s->opaque, &c->OwningThread);
    }
    return 0;
}
