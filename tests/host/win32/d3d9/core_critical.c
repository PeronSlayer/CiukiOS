/* fx-d3d89 round 4: the CiukiOS core's critical-section initialisation and
 * deletion inside the Direct3D host models (d3d9/platform.c, d3d/native.c).
 * sdk/win32/ntdll/critical.c is compiled here unchanged, its entry points
 * renamed core_* so they do not meet the models' own Wine-typed names. The
 * models call them for kernel32's InitializeCriticalSection(AndSpinCount),
 * InitializeCriticalSectionEx and DeleteCriticalSection, so DebugInfo is
 * exactly what the core gives: before round 4 the core left it NULL and Wine
 * 9.0's wined3d_lock_init_ store faulted here as on CiukiOS (the models used
 * to fill DebugInfo themselves, which hid it). The models keep a recursive
 * host mutex per section for the locking itself.
 *
 * The section and debug-block layouts the core writes match Wine's x86-64
 * ones where Wine reads them: DebugInfo at 0, LockCount at 8, RecursionCount
 * at 12, LockSemaphore at 24 (40 bytes, zeroed whole), and the debug block's
 * Spare[0] at 40 (asserted below). The process heap is the host allocator.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdlib.h>
#define RtlInitializeCriticalSectionEx core_RtlInitializeCriticalSectionEx
#define RtlInitializeCriticalSectionAndSpinCount core_RtlInitializeCriticalSectionAndSpinCount
#define RtlInitializeCriticalSection core_RtlInitializeCriticalSection
#define RtlDeleteCriticalSection core_RtlDeleteCriticalSection
#define RtlTryEnterCriticalSection core_RtlTryEnterCriticalSection
#define RtlIsCriticalSectionLockedByThread core_RtlIsCriticalSectionLockedByThread
#define RtlEnterCriticalSection core_RtlEnterCriticalSection
#define RtlLeaveCriticalSection core_RtlLeaveCriticalSection
#define RtlDllShutdownInProgress core_RtlDllShutdownInProgress
#define w32_process_exit_begin core_w32_process_exit_begin
#define w32_process_exit_current core_w32_process_exit_current
#define RtlAllocateHeap core_host_RtlAllocateHeap
#define RtlFreeHeap core_host_RtlFreeHeap
#define w32_model_teb core_host_teb
#include "../../../../sdk/win32/ntdll/critical.c"
_Static_assert(sizeof(void *) != 8 || (sizeof(RTL_CRITICAL_SECTION) == 40 &&
                                       offsetof(RTL_CRITICAL_SECTION, LockSemaphore) == 24 &&
                                       offsetof(RTL_CRITICAL_SECTION_DEBUG, Spare) == 40),
               "the core's section over Wine's x86-64 RTL_CRITICAL_SECTION");
static struct w32_peb core_host_peb = {.ProcessHeap = &core_host_peb};
static struct w32_teb core_host_thread = {.ProcessEnvironmentBlock = &core_host_peb};
_Thread_local struct w32_teb *core_host_teb = &core_host_thread;
/* Live debug blocks the core allocated (a model may check it returns to 0). */
unsigned d3d_core_debug_blocks;
void *W32API core_host_RtlAllocateHeap(void *heap, ULONG flags, uint32_t size) {
    if (heap != &core_host_peb || flags != HEAP_ZERO_MEMORY)
        abort();
    void *p = calloc(1, size);
    if (p)
        __atomic_add_fetch(&d3d_core_debug_blocks, 1, __ATOMIC_RELAXED);
    return p;
}
BOOLEAN W32API core_host_RtlFreeHeap(void *heap, ULONG flags, void *p) {
    (void)flags;
    if (heap != &core_host_peb || !p)
        abort();
    __atomic_sub_fetch(&d3d_core_debug_blocks, 1, __ATOMIC_RELAXED);
    free(p);
    return 1;
}
