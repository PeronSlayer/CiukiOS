/* SPDX-License-Identifier: LGPL-2.1-or-later
 * f5-20C (H1 finding), fx-d3d89 round 4: the critical-section debug blocks of
 * the CiukiOS ntdll (sdk/win32/ntdll/critical.c) against Wine 10.0's ntdll
 * (dlls/ntdll/sync.c RtlInitializeCriticalSectionEx, crit_sect_default_flags,
 * RtlDeleteCriticalSection) and the DebugInfo part of Wine 10.0's conformance
 * test dlls/kernel32/tests/sync.c test_crit_section (its "before Win8" branch,
 * broken(!!cs.DebugInfo), for the plain initialisers: CiukiOS is a Windows
 * 98-class system).
 *   - RtlInitializeCriticalSection(AndSpinCount) always gives a debug block;
 *     RtlInitializeCriticalSectionEx gives one only with FORCE_DEBUG_INFO and
 *     the (void *)-1 marker otherwise (NO_DEBUG_INFO too);
 *   - the Wine 9.0 wined3d_lock_init_ store through DebugInfo->Spare[0] after a
 *     plain initialisation lands in the block (it faulted at 0x14 before);
 *   - RtlDeleteCriticalSection frees exactly the blocks ntdll made, never a
 *     static Wine RTL_CRITICAL_SECTION_DEBUG, another section's block, the
 *     shared fallback block or (void *)-1, and leaves DebugInfo NULL;
 *   - a static initialiser works without an initialisation call;
 *   - without a process heap the shared block keeps DebugInfo valid.
 * Production ntdll heap and critical-section code, ASan/UBSan. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <w32/ntdll.h>
#include <w32/shims.h>
_Thread_local struct w32_teb *w32_model_teb;
struct ciuki_w32_compat w32_shims; /* no shim: plain heap */
static void *allocate(void *o, uint32_t n) { (void)o; return calloc(1, n); }
static void release(void *o, void *p, uint32_t n) { (void)o; (void)n; free(p); }
static uint32_t tid(void *o) { (void)o; return 7; }
void W32API RtlRaiseStatus(NTSTATUS status) { (void)status; abort(); }
#define NO_DEBUG ((void *)~(uintptr_t)0)
static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "critical line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static RTL_CRITICAL_SECTION_DEBUG *debug_of(RTL_CRITICAL_SECTION *c) { return c->DebugInfo; }
static int owned_by(RTL_CRITICAL_SECTION *c, void *heap) {
    RTL_CRITICAL_SECTION_DEBUG *d = debug_of(c);
    return d && d != NO_DEBUG && d->CreatorBackTraceIndex == W32_CS_DEBUG_OWNED && d->CriticalSection == c &&
           d->ProcessLocksList.Flink == &d->ProcessLocksList && d->ProcessLocksList.Blink == &d->ProcessLocksList &&
           !d->Type && !d->EntryCount && !d->ContentionCount && !d->Spare[0] && !d->Spare[1] &&
           RtlValidateHeap(heap, 0, d);
}
/* A Wine static initialiser (e.g. dlls/ntdll/loader.c loader_section). */
static RTL_CRITICAL_SECTION named;
static RTL_CRITICAL_SECTION_DEBUG named_debug = {
    0, 0, &named, {&named_debug.ProcessLocksList, &named_debug.ProcessLocksList}, 0, 0,
    {(uintptr_t)"critical_debug_test.c: named"}};
static RTL_CRITICAL_SECTION named = {&named_debug, -1, 0, 0, 0, 0};
/* Wine 9.0 dlls/wined3d/wined3d_private.h 4252-4264, the store that faulted. */
static void wined3d_lock_init_(RTL_CRITICAL_SECTION *lock, const char *name) {
    RtlInitializeCriticalSection(lock);
    if (lock->DebugInfo != NO_DEBUG)
        debug_of(lock)->Spare[0] = (uintptr_t)name;
}
static void wined3d_lock_cleanup(RTL_CRITICAL_SECTION *lock) {
    if (lock->DebugInfo != NO_DEBUG)
        debug_of(lock)->Spare[0] = 0;
    RtlDeleteCriticalSection(lock);
}
int main(void) {
    struct w32_teb teb = {0};
    struct w32_peb peb = {0};
    teb.ProcessEnvironmentBlock = &peb;
    w32_model_teb = &teb;
    const struct w32_services services = {.alloc = allocate, .free = release, .thread_id = tid};
    w32_set_services(&services);
    /* No process heap yet: the shared block, never NULL and never freed. */
    RTL_CRITICAL_SECTION early;
    CHECK(!RtlInitializeCriticalSection(&early) && early.DebugInfo && early.DebugInfo != NO_DEBUG &&
          early.LockCount == -1 && !early.RecursionCount && !early.OwningThread);
    RTL_CRITICAL_SECTION_DEBUG *shared = early.DebugInfo;
    CHECK(shared->CreatorBackTraceIndex != W32_CS_DEBUG_OWNED);
    void *heap = RtlCreateHeap(2, 0, 0, 0, 0, 0);
    CHECK(heap);
    peb.ProcessHeap = heap;
    CHECK(!RtlDeleteCriticalSection(&early) && !early.DebugInfo && early.LockCount == -1);
    CHECK(RtlValidateHeap(heap, 0, 0));

    /* Wine 10.0 test_crit_section (dlls/kernel32/tests/sync.c), DebugInfo part. */
    RTL_CRITICAL_SECTION cs;
    memset(&cs, 0, sizeof(cs));
    CHECK(!RtlInitializeCriticalSection(&cs) && owned_by(&cs, heap)); /* broken(!!cs.DebugInfo): before Win8 */
    CHECK(!RtlDeleteCriticalSection(&cs) && !cs.DebugInfo);
    memset(&cs, 0, sizeof(cs));
    CHECK(!RtlInitializeCriticalSectionEx(&cs, 0, 0) && cs.DebugInfo == NO_DEBUG);
    CHECK(!RtlDeleteCriticalSection(&cs) && !cs.DebugInfo);
    memset(&cs, 0, sizeof(cs));
    CHECK(!RtlInitializeCriticalSectionEx(&cs, 0, W32_CS_NO_DEBUG_INFO) && cs.DebugInfo == NO_DEBUG);
    CHECK(!RtlDeleteCriticalSection(&cs) && !cs.DebugInfo);
    memset(&cs, 0, sizeof(cs));
    CHECK(!RtlInitializeCriticalSectionEx(&cs, 0, W32_CS_FORCE_DEBUG_INFO) && owned_by(&cs, heap));
    void *block = cs.DebugInfo;
    CHECK(RtlTryEnterCriticalSection(&cs) && cs.OwningThread == 7 && !cs.LockCount && cs.RecursionCount == 1);
    CHECK(!RtlLeaveCriticalSection(&cs) && cs.LockCount == -1 && !cs.OwningThread);
    cs.DebugInfo = NULL; /* the test then detaches the block: locking does not need it */
    CHECK(RtlTryEnterCriticalSection(&cs));
    CHECK(!RtlLeaveCriticalSection(&cs));
    CHECK(!RtlDeleteCriticalSection(&cs) && !cs.DebugInfo && RtlValidateHeap(heap, 0, block));
    CHECK(RtlFreeHeap(heap, 0, block));
    /* Wine 10.0: FORCE_DEBUG_INFO is the only flag that decides (it wins over NO_DEBUG_INFO). */
    CHECK(!RtlInitializeCriticalSectionEx(&cs, 0, W32_CS_FORCE_DEBUG_INFO | W32_CS_NO_DEBUG_INFO) &&
          owned_by(&cs, heap));
    CHECK(!RtlDeleteCriticalSection(&cs) && !cs.DebugInfo);
    CHECK(!RtlInitializeCriticalSectionAndSpinCount(&cs, 4000) && owned_by(&cs, heap) && cs.SpinCount == 4000);
    CHECK(!RtlDeleteCriticalSection(&cs) && !cs.DebugInfo);
    CHECK(RtlInitializeCriticalSectionEx(0, 0, 0) == STATUS_INVALID_PARAMETER);

    /* Wine 9.0 wined3d_lock_init_ (device.c 5370 bo_map_lock, adapter_gl.c 4338
     * allocator_cs) after a plain InitializeCriticalSection. */
    RTL_CRITICAL_SECTION bo_map_lock;
    wined3d_lock_init_(&bo_map_lock, "device.c: wined3d_device.bo_map_lock");
    CHECK(bo_map_lock.DebugInfo != NO_DEBUG &&
          !strcmp((const char *)debug_of(&bo_map_lock)->Spare[0], "device.c: wined3d_device.bo_map_lock"));
    block = bo_map_lock.DebugInfo;
    CHECK(!RtlEnterCriticalSection(&bo_map_lock) && !RtlLeaveCriticalSection(&bo_map_lock));
    wined3d_lock_cleanup(&bo_map_lock);
    CHECK(!bo_map_lock.DebugInfo && !RtlValidateHeap(heap, 0, block));

    /* Owned block: freed, section reset. */
    RTL_CRITICAL_SECTION owned;
    CHECK(!RtlInitializeCriticalSection(&owned) && owned_by(&owned, heap));
    RTL_CRITICAL_SECTION_DEBUG *debug = owned.DebugInfo;
    CHECK(sizeof(void *) != 4 || sizeof(*debug) == 32);
    debug->Spare[0] = (uintptr_t)"critical_debug_test.c: owned"; /* named and not cleared: still freed */
    CHECK(!RtlDeleteCriticalSection(&owned) && !owned.DebugInfo && owned.LockCount == -1);
    CHECK(!RtlValidateHeap(heap, 0, debug) && RtlValidateHeap(heap, 0, 0));
    /* Wine's static named debug block (static initialiser, no init call). */
    CHECK(!RtlEnterCriticalSection(&named) && named.OwningThread == 7 && !RtlEnterCriticalSection(&named) &&
          named.RecursionCount == 2);
    CHECK(!RtlLeaveCriticalSection(&named) && !RtlLeaveCriticalSection(&named) && named.LockCount == -1);
    CHECK(!RtlDeleteCriticalSection(&named) && !named.DebugInfo && named_debug.Spare[0] &&
          named_debug.CriticalSection == &named);
    /* A marked block of another section and (void *)-1 are not freed. */
    RTL_CRITICAL_SECTION other;
    CHECK(!RtlInitializeCriticalSection(&owned));
    CHECK(!RtlInitializeCriticalSection(&other));
    debug = other.DebugInfo;
    other.DebugInfo = owned.DebugInfo;
    CHECK(!RtlDeleteCriticalSection(&other) && RtlValidateHeap(heap, 0, owned.DebugInfo));
    CHECK(RtlFreeHeap(heap, 0, debug));
    other.DebugInfo = NO_DEBUG;
    CHECK(!RtlDeleteCriticalSection(&other) && !other.DebugInfo);
    /* An owned section still held is refused and keeps its block. */
    debug = owned.DebugInfo;
    owned.OwningThread = 7;
    CHECK(RtlDeleteCriticalSection(&owned) == STATUS_INVALID_PARAMETER && RtlValidateHeap(heap, 0, debug));
    owned.OwningThread = 0;
    CHECK(!RtlDeleteCriticalSection(&owned) && !RtlValidateHeap(heap, 0, debug));
    /* A private heap (Wine 10.0 heap.c RtlCreateHeap: FORCE_DEBUG_INFO, then
     * DebugInfo->Spare[0] = "heap.cs"; RtlDestroyHeap clears it and deletes). */
    void *private_heap = RtlCreateHeap(2, 0, 0, 0, 0, 0);
    CHECK(private_heap && private_heap != heap && RtlValidateHeap(heap, 0, 0));
    CHECK(RtlDestroyHeap(private_heap) == 0 && RtlValidateHeap(heap, 0, 0));
    /* fx-q3cpu: the first heap is Wine 10.0's main process heap, which
     * RtlDestroyHeap never destroys (it returns the handle, as HeapDestroy
     * of the process heap fails on Windows). */
    CHECK(RtlValidateHeap(heap, 0, 0) && RtlDestroyHeap(heap) == heap);
    printf("PASS critical section debug blocks: plain init and FORCE give owned blocks, Ex without FORCE the "
           "(void *)-1 marker, Wine 9 wined3d_lock_init store, owned freed, static and foreign kept, "
           "shared block before the heap (%u checks)\n",
           checks);
    return 0;
}
