/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include <w32/ntdll.h>
/* fx-d3d89 round 4: every section gets its RTL_CRITICAL_SECTION_DEBUG, as
 * Windows XP and Wine's ntdll give one (Wine 10.0 dlls/ntdll/sync.c
 * RtlInitializeCriticalSectionEx and crit_sect_default_flags). Reused Wine
 * DLLs name a section through it after a plain InitializeCriticalSection
 * (Wine 9.0 wined3d_lock_init_, wined3d_private.h 4253-4257, and the idiom
 * `cs.DebugInfo->Spare[0] = (DWORD_PTR)(__FILE__ ": name")`); a NULL
 * DebugInfo made that store fault at 0x18 (Spare[0] on i386). The block comes from the process
 * heap and is marked W32_CS_DEBUG_OWNED, so RtlDeleteCriticalSection frees
 * exactly the blocks made here. Before the process heap exists, or when it
 * is exhausted, the section gets the shared static block below: DebugInfo is
 * never NULL after a forced initialisation (Wine leaves NULL there, and the
 * same store would fault), and the shared block is never freed. */
static RTL_CRITICAL_SECTION_DEBUG shared_debug = {
    .ProcessLocksList = {&shared_debug.ProcessLocksList, &shared_debug.ProcessLocksList}};
static RTL_CRITICAL_SECTION_DEBUG *debug_block(RTL_CRITICAL_SECTION *c) {
    struct w32_teb *teb = NtCurrentTeb();
    void *heap = teb && teb->ProcessEnvironmentBlock ? teb->ProcessEnvironmentBlock->ProcessHeap : 0;
    RTL_CRITICAL_SECTION_DEBUG *debug = heap ? RtlAllocateHeap(heap, HEAP_ZERO_MEMORY, sizeof(*debug)) : 0;
    if (!debug)
        return &shared_debug;
    debug->CreatorBackTraceIndex = W32_CS_DEBUG_OWNED;
    debug->CriticalSection = c;
    debug->ProcessLocksList.Flink = debug->ProcessLocksList.Blink = &debug->ProcessLocksList;
    return debug;
}
/* Wine 10.0 RtlInitializeCriticalSectionEx: RTL_CRITICAL_SECTION_FLAG_FORCE_DEBUG_INFO
 * (0x10000000) allocates the debug block; without it DebugInfo is Wine's
 * no-debug-info marker (void *)-1, which RTL_CRITICAL_SECTION_FLAG_NO_DEBUG_INFO
 * (0x01000000) therefore also gives. The other flag bits are not acted on
 * (Wine: DYNAMIC_SPIN and STATIC_INIT are FIXME semi-stubs). */
NTSTATUS W32API RtlInitializeCriticalSectionEx(RTL_CRITICAL_SECTION *c, ULONG spin, ULONG flags) {
    if (!c)
        return STATUS_INVALID_PARAMETER;
    w32_fill(c, 0, sizeof(*c));
    c->LockCount = -1;
    c->SpinCount = spin;
    c->DebugInfo = flags & W32_CS_FORCE_DEBUG_INFO ? (void *)debug_block(c) : (void *)~(uintptr_t)0;
    return 0;
}
/* Wine 10.0 crit_sect_default_flags: FORCE_DEBUG_INFO below Windows 8 (6.2);
 * CiukiOS is a Windows 98-class system, so the plain initialisers always
 * create the block, as Windows XP's RtlInitializeCriticalSectionAndSpinCount
 * does (RtlpAllocateDebugInfo). */
NTSTATUS W32API RtlInitializeCriticalSectionAndSpinCount(RTL_CRITICAL_SECTION *c, ULONG spin) {
    return RtlInitializeCriticalSectionEx(c, spin, W32_CS_FORCE_DEBUG_INFO);
}
NTSTATUS W32API RtlInitializeCriticalSection(RTL_CRITICAL_SECTION *c) {
    return RtlInitializeCriticalSectionEx(c, 0, W32_CS_FORCE_DEBUG_INFO);
}
/* Frees only a debug block made here (W32_CS_DEBUG_OWNED and this section's);
 * a static Wine RTL_CRITICAL_SECTION_DEBUG (a named static initialiser), the
 * shared block and (void *)-1 are not owned. The section is left deleted:
 * DebugInfo NULL, as Wine 10.0 RtlDeleteCriticalSection leaves an allocated or
 * marker section and Windows XP zeroes it. */
NTSTATUS W32API RtlDeleteCriticalSection(RTL_CRITICAL_SECTION *c) {
    if (!c || c->OwningThread)
        return STATUS_INVALID_PARAMETER;
    RTL_CRITICAL_SECTION_DEBUG *debug = c->DebugInfo;
    struct w32_teb *teb = NtCurrentTeb();
    if (debug && debug != (void *)~(uintptr_t)0 && debug->CreatorBackTraceIndex == W32_CS_DEBUG_OWNED &&
        debug->CriticalSection == c && teb && teb->ProcessEnvironmentBlock &&
        teb->ProcessEnvironmentBlock->ProcessHeap)
        RtlFreeHeap(teb->ProcessEnvironmentBlock->ProcessHeap, 0, debug);
    w32_fill(c, 0, sizeof(*c));
    c->LockCount = -1;
    return 0;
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
