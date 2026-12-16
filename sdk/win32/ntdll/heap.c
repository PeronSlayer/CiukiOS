/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors.
 *
 * The Win32 heap is Wine 10.0's dlls/ntdll/heap.c (tag wine-10.0, commit
 * b073859675060c9211fcbccfd90e4e87520dc2c2, the version config/wine-pin.json
 * pins for the reused Wine DLLs), built unmodified from
 * third_party/wine/ntdll/heap.c: segregated free lists in 64 KiB-aligned
 * subheaps that commit and decommit on demand, blocks of 512 KiB and more in
 * their own regions, and the Low Fragmentation Heap front end for frequent
 * small sizes (fx-q3cpu round 2; it replaces the original CiukiOS heap).
 * Its platform glue (virtual memory, locking, atomics, debug flags) is
 * wine_heap/wine_heap_glue.h. This unit exports the CiukiOS prototypes of
 * w32/ntdll.h over Wine's functions and applies the per-title heap shims of
 * the personality contract there (f5-16: heap-zero zeroes new blocks,
 * heap-pad adds N bytes the caller does not see in HeapSize/HeapWalk). */
#include "wine_heap/wine_heap_glue.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wsign-compare"
/* Host sanitizer builds only (no effect on the production objects): the
 * first RtlWalkHeap call runs Wine's contains() on lpData NULL (pointer
 * arithmetic on NULL, never dereferenced). On 64-bit host models Wine's
 * layout also puts 8-byte block headers at 8 mod 16 while struct entry is
 * declared 16-byte aligned; on i386 (BLOCK_ALIGN 8, the only CiukiOS target)
 * the two coincide, so the alignment check stays on for i686 builds. */
#if defined(__i386__)
#pragma clang attribute push(__attribute__((no_sanitize("pointer-overflow"))), apply_to = function)
#else
#pragma clang attribute push(__attribute__((no_sanitize("pointer-overflow", "alignment"))), apply_to = function)
#endif
#include "../../../third_party/wine/ntdll/heap.c"
#pragma clang attribute pop
#pragma clang diagnostic pop
#undef RtlCreateHeap
#undef RtlDestroyHeap
#undef RtlAllocateHeap
#undef RtlFreeHeap
#undef RtlReAllocateHeap
#undef RtlCompactHeap
#undef RtlLockHeap
#undef RtlUnlockHeap
#undef RtlSizeHeap
#undef RtlValidateHeap
#undef RtlWalkHeap
#undef RtlGetProcessHeaps
#undef RtlQueryHeapInformation
#undef RtlSetHeapInformation
#undef RtlGetUserInfoHeap
#undef RtlSetUserValueHeap
#undef RtlSetUserFlagsHeap
#undef TRACE
#undef WARN
#undef FIXME
#undef ERR
#undef TRACE_ON
#undef WARN_ON
#undef max
#undef min
#undef Peb
#undef SetLastError
#undef NtAllocateVirtualMemory
#undef NtFreeVirtualMemory
#undef InterlockedIncrement
#undef InterlockedAnd
#undef InterlockedOr
#undef InterlockedCompareExchange
#undef InterlockedExchangePointer
#undef InterlockedCompareExchangePointer
#undef RTL_CRITICAL_SECTION
#undef RTL_CRITICAL_SECTION_DEBUG
#undef RtlInitializeCriticalSectionEx
#undef RtlEnterCriticalSection
#undef RtlLeaveCriticalSection
#undef RtlDeleteCriticalSection
#include <w32/shims.h>

/* Wine's ERR channel (on by default under Wine): heap corruption and invalid
 * handles, at most 8 records per process. */
void wine_heap_err(const char *format, ...) {
    static volatile LONG reported;
    if (__atomic_add_fetch(&reported, 1, __ATOMIC_RELAXED) > 8)
        return;
#ifdef W32_HOST_MODEL
    (void)format;
#else
    char text[160];
    va_list args;
    va_start(args, format);
    _vsnprintf(text, sizeof(text) - 1, format, args);
    va_end(args);
    text[sizeof(text) - 1] = 0;
    for (char *p = text; *p; p++)
        if (*p == '\n')
            *p = 0;
    w32_diag("error", "heap", text);
#endif
}

/* The loader's thread exit (w32_ldr_thread_detach), as Wine's
 * LdrShutdownThread calls heap_thread_detach: the thread's LFH affinity
 * groups go back to their bins. */
void w32_heap_thread_detach(void) {
    if (process_heap)
        heap_thread_detach();
}

#if defined(__i386__)
_Static_assert(__builtin_offsetof(struct heap, auto_flags) == 0x0c, "XP heap Flags mirror");
_Static_assert(__builtin_offsetof(struct heap, unknown2) == 0x10, "XP heap ForceFlags mirror");
#endif

static ULONG shim_flags(ULONG flags) {
    return flags | ((w32_shims.mask & W32_SHIM_BIT(W32_SH_HEAP_ZERO)) ? HEAP_ZERO_MEMORY : 0);
}
/* HeapCreate(HEAP_GENERATE_EXCEPTIONS) makes every HeapAlloc/HeapReAlloc
 * failure raise (Microsoft, HeapCreate; the previous CiukiOS heap did so).
 * Wine 10.0 passes only the call's flags to heap_set_status, so the heap's
 * flag is added here. The magic read is the one unsafe_heap_from_handle
 * makes of the same handle. */
static ULONG heap_exceptions(void *handle) {
    const struct heap *heap = handle;
    return heap && heap->magic == HEAP_MAGIC ? heap->flags & HEAP_GENERATE_EXCEPTIONS : 0;
}
/* heap-pad: the block carries N more bytes than requested. A request the pad
 * would overflow is passed on as one Wine refuses (STATUS_NO_MEMORY, raised
 * under HEAP_GENERATE_EXCEPTIONS). */
static SIZE_T shim_size(uint32_t size) {
    uint32_t pad = w32_shims.heap_pad;
    return size > 0xffffffffu - pad ? ~(SIZE_T)0 : (SIZE_T)size + pad;
}
/* The caller holds Wine's recursive process heap lock from before the list
 * mutation through publication or rollback. The first heap is created at
 * single-threaded startup, before there is a lock or a vector to grow.
 * The host adapters can supply a standalone PEB without a trailing page. */
static void *initial_heaps[(4096 - 0x210) / 4];
static void **heap_vector;
static ULONG heap_capacity, heap_count;
static int publish_heaps_locked(void) {
    struct w32_teb *teb = NtCurrentTeb();
    struct w32_peb *peb = teb ? teb->ProcessEnvironmentBlock : 0;
    if (!peb || !process_heap) return 1;
    if (!heap_vector) {
        heap_capacity = ARRAY_SIZE(initial_heaps);
        heap_vector = peb->ProcessHeaps == (void **)(peb + 1) &&
                      peb->MaximumNumberOfHeaps == heap_capacity ? peb->ProcessHeaps : initial_heaps;
    }
    ULONG count = wine_RtlGetProcessHeaps(heap_capacity, heap_vector);
    if (count > heap_capacity) {
        ULONG capacity = heap_capacity;
        while (capacity < count) capacity *= 2;
        void **larger = wine_RtlAllocateHeap(process_heap, 0, capacity * sizeof(void *));
        /* Wine leaves an undersized destination untouched. A failed
         * growth can therefore roll back without republishing it. */
        if (!larger) return 0;
        wine_RtlGetProcessHeaps(capacity, larger);
        void **old = heap_capacity > ARRAY_SIZE(initial_heaps) ? heap_vector : 0;
        heap_vector = larger;
        heap_capacity = capacity;
        peb->ProcessHeaps = larger;
        if (old) wine_RtlFreeHeap(process_heap, 0, old);
    }
    for (ULONG i = count; i < heap_count; i++) heap_vector[i] = 0;
    heap_count = count;
    peb->ProcessHeap = process_heap;
    peb->ProcessHeaps = heap_vector;
    peb->MaximumNumberOfHeaps = heap_capacity;
    peb->NumberOfHeaps = count;
    return 1;
}
void *W32API RtlCreateHeap(ULONG flags, void *base, uint32_t reserve, uint32_t commit, void *lock,
                           void *params) {
    RTL_CRITICAL_SECTION *cs = process_heap ? (void *)&process_heap->cs : 0;
    if (cs && RtlEnterCriticalSection(cs)) return 0;
    struct heap *heap = wine_RtlCreateHeap(flags, base, reserve, commit, lock, params);
    /* The allocator uses Wine's modern prefix. XP programs inspect Flags
     * at 0x0C and ForceFlags at 0x10; these otherwise-unused words mirror
     * the real flags, including explicitly requested exception flags. */
    if (heap) {
        heap->auto_flags = heap->flags;
        heap->unknown2[0] = heap->force_flags;
        if (!publish_heaps_locked()) {
            wine_RtlDestroyHeap(heap);
            heap = 0;
        }
    }
    if (cs) RtlLeaveCriticalSection(cs);
    return heap;
}
void *W32API RtlDestroyHeap(void *heap) {
    if (!heap || !process_heap) return heap;
    RTL_CRITICAL_SECTION *cs = (void *)&process_heap->cs;
    if (RtlEnterCriticalSection(cs)) return heap;
    void *result = wine_RtlDestroyHeap(heap);
    if (!result) publish_heaps_locked(); /* removal cannot require growth */
    RtlLeaveCriticalSection(cs);
    return result;
}
void *W32API RtlAllocateHeap(void *heap, ULONG flags, uint32_t size) {
    return wine_RtlAllocateHeap(heap, shim_flags(flags) | heap_exceptions(heap), shim_size(size));
}
BOOLEAN W32API RtlFreeHeap(void *heap, ULONG flags, void *ptr) { return wine_RtlFreeHeap(heap, flags, ptr); }
void *W32API RtlReAllocateHeap(void *heap, ULONG flags, void *ptr, uint32_t size) {
    return wine_RtlReAllocateHeap(heap, shim_flags(flags) | heap_exceptions(heap), ptr, shim_size(size));
}
uint32_t W32API RtlSizeHeap(void *heap, ULONG flags, const void *ptr) {
    SIZE_T size = wine_RtlSizeHeap(heap, flags, ptr);
    uint32_t pad = w32_shims.heap_pad;
    if (size == ~(SIZE_T)0)
        return 0xffffffffu;
    return size >= pad ? (uint32_t)(size - pad) : 0;
}
BOOLEAN W32API RtlValidateHeap(void *heap, ULONG flags, const void *ptr) {
    return wine_RtlValidateHeap(heap, flags, ptr);
}
BOOLEAN W32API RtlLockHeap(void *heap) { return wine_RtlLockHeap(heap); }
BOOLEAN W32API RtlUnlockHeap(void *heap) { return wine_RtlUnlockHeap(heap); }
NTSTATUS W32API RtlWalkHeap(void *heap, struct w32_heap_entry *entry) {
    _Static_assert(sizeof(struct w32_heap_entry) == sizeof(struct rtl_heap_entry) &&
                       offsetof(struct w32_heap_entry, Flags) == offsetof(struct rtl_heap_entry, wFlags) &&
                       offsetof(struct w32_heap_entry, u) == offsetof(struct rtl_heap_entry, Region),
                   "w32_heap_entry is Wine's rtl_heap_entry");
    NTSTATUS status = wine_RtlWalkHeap(heap, entry);
    uint32_t pad = w32_shims.heap_pad;
    if (!status && pad && (entry->Flags & RTL_HEAP_ENTRY_BUSY) && entry->DataSize >= pad)
        entry->DataSize -= pad;
    return status;
}
/* fx-q3cpu round 3 (lead decision 2026-11-21 18:30 item 3): the other NT
 * heap functions of Wine 10.0's heap.c, exported as Windows' ntdll does
 * (Wine ntdll.spec: RtlGetProcessHeaps 765, RtlQueryHeapInformation 937,
 * RtlSetHeapInformation 1014, RtlGetUserInfoHeap 777, RtlSetUserValueHeap
 * 1041, RtlSetUserFlagsHeap 1040, RtlCompactHeap 543). */
ULONG W32API RtlGetProcessHeaps(ULONG count, void **heaps) { return wine_RtlGetProcessHeaps(count, (HANDLE *)heaps); }
NTSTATUS W32API RtlQueryHeapInformation(void *heap, uint32_t info_class, void *info, uintptr_t size,
                                        uintptr_t *size_out) {
    return wine_RtlQueryHeapInformation(heap, (HEAP_INFORMATION_CLASS)info_class, info, size, (SIZE_T *)size_out);
}
NTSTATUS W32API RtlSetHeapInformation(void *heap, uint32_t info_class, void *info, uintptr_t size) {
    return wine_RtlSetHeapInformation(heap, (HEAP_INFORMATION_CLASS)info_class, info, size);
}
BOOLEAN W32API RtlGetUserInfoHeap(void *heap, ULONG flags, void *ptr, void **user_value, ULONG *user_flags) {
    return wine_RtlGetUserInfoHeap(heap, flags, ptr, user_value, user_flags);
}
BOOLEAN W32API RtlSetUserValueHeap(void *heap, ULONG flags, void *ptr, void *user_value) {
    return wine_RtlSetUserValueHeap(heap, flags, ptr, user_value);
}
BOOLEAN W32API RtlSetUserFlagsHeap(void *heap, ULONG flags, void *ptr, ULONG clear, ULONG set) {
    return wine_RtlSetUserFlagsHeap(heap, flags, ptr, clear, set);
}
/* Windows returns the size of the largest committed free block (Microsoft
 * Learn, HeapCompact). Wine 10.0's RtlCompactHeap is a FIXME stub returning
 * 0 (heap.c 2279), so this export is the one that does not call Wine's
 * function: it reads Wine's own walk (the computation kernel32 HeapCompact
 * made in round 2). An invalid heap: 0 and ERROR_INVALID_HANDLE. */
ULONG W32API RtlCompactHeap(void *heap, ULONG flags) {
    (void)flags;
    struct w32_heap_entry e = {0};
    ULONG largest = 0;
    NTSTATUS status;
    while (!(status = RtlWalkHeap(heap, &e)))
        if (!(e.Flags & (W32_HEAP_ENTRY_BUSY | W32_HEAP_ENTRY_REGION | W32_HEAP_ENTRY_UNCOMMITTED)) &&
            e.DataSize > largest)
            largest = (ULONG)e.DataSize;
    if (status != STATUS_NO_MORE_ENTRIES) {
        wine_heap_set_error(6); /* ERROR_INVALID_HANDLE */
        return 0;
    }
    return largest;
}
