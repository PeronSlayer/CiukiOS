/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors.
 *
 * Platform glue for Wine 10.0's dlls/ntdll/heap.c (fx-q3cpu round 2). The
 * upstream file is built unmodified from third_party/wine/ntdll/heap.c; its
 * #include lines resolve to the headers in this directory, which all include
 * this one. Only what the file needs from Wine's headers and from the rest of
 * Wine's ntdll is defined here, mapped onto the CiukiOS core:
 *
 *   - types and constants: Wine 10.0 include/windef.h, winnt.h, winternl.h,
 *     ntstatus.h values (identical to the NT DDK values);
 *   - virtual memory: NtAllocateVirtualMemory / NtFreeVirtualMemory of the
 *     CiukiOS ntdll (native.c, W32_VM_ALLOC / W32_VM_FREE reserve, commit,
 *     decommit and release of the calling process);
 *   - locking: the core's RTL_CRITICAL_SECTION; RtlInitializeCriticalSectionEx
 *     with RTL_CRITICAL_SECTION_FLAG_FORCE_DEBUG_INFO allocates the debug block
 *     as kernel32 InitializeCriticalSectionEx does (W32_CS_DEBUG_OWNED);
 *   - Interlocked*, ReadNoFence/ReadAcquire/WriteRelease, BitScan*: compiler
 *     atomics with the documented semantics;
 *   - the SList (Low Fragmentation Heap group lists): Wine 10.0 sync.c
 *     RtlInterlockedPushEntrySList/PopEntrySList, i386 8-byte header with
 *     CMPXCHG8B (every baseline CPU has it); the host model uses a spin lock;
 *   - debug flags: CiukiOS has no NtGlobalFlag (RtlGetNtGlobalFlags is 0) and
 *     no Wine debug channels (TRACE/WARN/FIXME compile to nothing, as Wine's
 *     default WINEDEBUG leaves them off); ERR goes to w32_diag, at most 8
 *     times per process;
 *   - the exported names: every public function of the file is compiled as
 *     wine_<name>; sdk/win32/ntdll/heap.c exports the CiukiOS prototypes
 *     (w32/ntdll.h) over them and applies the heap-pad/heap-zero shims there.
 */
#ifndef CIUKI_WINE_HEAP_GLUE_H
#define CIUKI_WINE_HEAP_GLUE_H
#include <w32/ntdll.h>

/* windef.h / winnt.h base types (the same as w32/kernel32.h where both exist). */
typedef uint8_t BYTE;
typedef uint16_t WORD;
typedef uint32_t DWORD;
typedef unsigned int UINT;
typedef int32_t BOOL;
typedef void *HANDLE;
typedef void *LPVOID;
typedef void *PVOID;
typedef uintptr_t ULONG_PTR;
typedef uintptr_t DWORD_PTR;
typedef uintptr_t UINT_PTR;
typedef uintptr_t SIZE_T;
typedef uint64_t ULONGLONG;
#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#define WINAPI W32API
#define DECLSPEC_HOTPATCH
#define DECLSPEC_ALIGN(x) __attribute__((aligned(x)))
#define C_ASSERT(e) _Static_assert(e, #e)
#define CONTAINING_RECORD(address, type, field) ((type *)((char *)(address) - offsetof(type, field)))
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define max(a, b) (((a) > (b)) ? (a) : (b))
#define min(a, b) (((a) < (b)) ? (a) : (b))

/* ntstatus.h */
#ifndef STATUS_UNSUCCESSFUL
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xc0000001)
#endif
#ifndef STATUS_INVALID_INFO_CLASS
#define STATUS_INVALID_INFO_CLASS ((NTSTATUS)0xc0000003)
#endif
#ifndef STATUS_ACCESS_VIOLATION
#define STATUS_ACCESS_VIOLATION ((NTSTATUS)0xc0000005)
#endif
#ifndef STATUS_INVALID_HANDLE
#define STATUS_INVALID_HANDLE ((NTSTATUS)0xc0000008)
#endif
#ifndef STATUS_NO_MORE_ENTRIES
#define STATUS_NO_MORE_ENTRIES ((NTSTATUS)0x8000001a)
#endif

/* winnt.h: heap creation flags beyond w32/ntdll.h, memory and protection. */
#define HEAP_DISABLE_COALESCE_ON_FREE 0x00000080
#define HEAP_CREATE_ALIGN_16 0x00010000
#define HEAP_CREATE_ENABLE_TRACING 0x00020000
#define HEAP_CREATE_ENABLE_EXECUTE 0x00040000
#define HEAP_SHARED 0x04000000
#define MEM_COMMIT 0x00001000
#define MEM_RESERVE 0x00002000
#define MEM_DECOMMIT 0x00004000
#define MEM_RELEASE 0x00008000
#define PAGE_READWRITE 0x04
#define PAGE_EXECUTE_READWRITE 0x40
#define RTL_CRITICAL_SECTION_FLAG_FORCE_DEBUG_INFO 0x10000000
#define ERROR_INVALID_PARAMETER 87
typedef enum { HeapCompatibilityInformation = 0, HeapEnableTerminationOnCorruption = 1 } HEAP_INFORMATION_CLASS;
typedef struct _RTL_HEAP_PARAMETERS RTL_HEAP_PARAMETERS;

/* winternl.h: global flags. CiukiOS has no NtGlobalFlag (Windows 98 has
 * none); the heap's debug options stay as Wine's defaults leave them. */
#define FLG_HEAP_ENABLE_TAIL_CHECK 0x00000010
#define FLG_HEAP_ENABLE_FREE_CHECK 0x00000020
#define FLG_HEAP_VALIDATE_PARAMETERS 0x00000040
#define FLG_HEAP_VALIDATE_ALL 0x00000080
#define FLG_HEAP_ENABLE_TAGGING 0x00000800
#define FLG_HEAP_DISABLE_COALESCING 0x00200000
#define FLG_HEAP_PAGE_ALLOCS 0x02000000
#define RtlGetNtGlobalFlags() 0u
/* Wine's TEB names the PEB pointer Peb; the core's struct calls it
 * ProcessEnvironmentBlock (the same NT field at 0x30). */
#define Peb ProcessEnvironmentBlock
#define NtCurrentProcess() ((HANDLE)~(ULONG_PTR)0)

/* Atomics (Wine winnt.h inline Interlocked* and Read/Write barriers). */
static inline LONG wine_heap_increment(volatile LONG *p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
static inline LONG wine_heap_and(volatile LONG *p, LONG v) { return __atomic_fetch_and(p, v, __ATOMIC_SEQ_CST); }
static inline LONG wine_heap_or(volatile LONG *p, LONG v) { return __atomic_fetch_or(p, v, __ATOMIC_SEQ_CST); }
static inline LONG wine_heap_cmpxchg(volatile LONG *p, LONG value, LONG expected) {
    __atomic_compare_exchange_n(p, &expected, value, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}
static inline void *wine_heap_xchg_ptr(void *volatile *p, void *value) {
    return __atomic_exchange_n(p, value, __ATOMIC_SEQ_CST);
}
static inline void *wine_heap_cmpxchg_ptr(void *volatile *p, void *value, void *expected) {
    __atomic_compare_exchange_n(p, &expected, value, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}
static inline LONG wine_heap_read_relaxed(volatile const LONG *p) { return __atomic_load_n(p, __ATOMIC_RELAXED); }
static inline LONG wine_heap_read_acquire(volatile const LONG *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline void wine_heap_write_release(volatile LONG *p, LONG v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }
static inline BOOLEAN wine_heap_bsf(DWORD *index, uint64_t mask) {
    if (!mask)
        return 0;
    *index = (DWORD)__builtin_ctzll(mask);
    return 1;
}
static inline BOOLEAN wine_heap_bsr(DWORD *index, uint64_t mask) {
    if (!mask)
        return 0;
    *index = (DWORD)(63 - __builtin_clzll(mask));
    return 1;
}
#define InterlockedIncrement(p) wine_heap_increment(p)
#define InterlockedAnd(p, v) wine_heap_and(p, (LONG)(v))
#define InterlockedOr(p, v) wine_heap_or(p, (LONG)(v))
#define InterlockedCompareExchange(p, v, e) wine_heap_cmpxchg(p, (LONG)(v), (LONG)(e))
#define InterlockedExchangePointer(p, v) wine_heap_xchg_ptr(p, v)
#define InterlockedCompareExchangePointer(p, v, e) wine_heap_cmpxchg_ptr(p, v, e)
#define ReadNoFence(p) wine_heap_read_relaxed(p)
#define ReadAcquire(p) wine_heap_read_acquire(p)
#define WriteRelease(p, v) wine_heap_write_release(p, (LONG)(v))
#define BitScanForward(i, m) wine_heap_bsf(i, m)
#define BitScanReverse(i, m) wine_heap_bsr(i, m)

/* The SList of the LFH bins (winnt.h SLIST_ENTRY/SLIST_HEADER; algorithm of
 * Wine 10.0 dlls/ntdll/sync.c). Wine's pop reads entry->Next inside
 * __TRY/__EXCEPT_PAGE_FAULT because another thread may free the entry;
 * fx-q3cpu round 3: so does this one, with the core's frame (w32/seh_try.h),
 * so a pop racing with the release of a whole LFH group is tolerated as on
 * Wine (the faulting read is retried after the failed compare-exchange). */
#if defined(__i386__)
#include <w32/seh_try.h>
typedef struct _SLIST_ENTRY {
    struct _SLIST_ENTRY *Next;
} SLIST_ENTRY;
/* 8-byte aligned as on the MSVC target, so CMPXCHG8B never splits a line. */
typedef union __attribute__((aligned(8))) _SLIST_HEADER {
    ULONGLONG Alignment;
    struct {
        SLIST_ENTRY Next;
        WORD Depth;
        WORD Sequence;
    };
} SLIST_HEADER;
static inline void wine_heap_slist_init(SLIST_HEADER *list) { list->Alignment = 0; }
static inline WORD wine_heap_slist_depth(SLIST_HEADER *list) { return list->Depth; }
static inline SLIST_ENTRY *wine_heap_slist_push(SLIST_HEADER *list, SLIST_ENTRY *entry) {
    SLIST_HEADER old, new;
    new.Next.Next = entry;
    old.Alignment = __atomic_load_n(&list->Alignment, __ATOMIC_RELAXED);
    do {
        entry->Next = old.Next.Next;
        new.Depth = old.Depth + 1;
        new.Sequence = old.Sequence + 1;
    } while (!__atomic_compare_exchange_n(&list->Alignment, &old.Alignment, new.Alignment, 0,
                                          __ATOMIC_SEQ_CST, __ATOMIC_RELAXED));
    return old.Next.Next;
}
/* Wine 10.0 sync.c 1131-1147 (i386): the read of entry->Next may fault when
 * another thread popped the entry and released its page; the __EXCEPT block
 * leaves `new` as it is, as Wine's, and the compare-exchange then fails
 * because that pop changed the header (depth and sequence). Not inlined:
 * __builtin_setjmp's function keeps its own frame. */
static __attribute__((noinline, unused)) SLIST_ENTRY *wine_heap_slist_pop(SLIST_HEADER *list) {
    SLIST_HEADER old, new;
    SLIST_ENTRY *entry;
    do {
        old.Alignment = __atomic_load_n(&list->Alignment, __ATOMIC_ACQUIRE);
        if (!(entry = old.Next.Next))
            return 0;
        /* entry could be deleted by another thread */
        __TRY
        {
            new.Next.Next = entry->Next;
            new.Depth = old.Depth - 1;
            new.Sequence = old.Sequence + 1;
        }
        __EXCEPT_PAGE_FAULT
        {
        }
        __ENDTRY
    } while (!__atomic_compare_exchange_n(&list->Alignment, &old.Alignment, new.Alignment, 0,
                                          __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE));
    return entry;
}
#else /* host model (x86-64): same list, serialized by a spin lock */
/* Win64 winnt.h: SLIST_ENTRY is 16-byte aligned, which places the LFH
 * group's first block (heap.c struct group) on the 64-bit BLOCK_ALIGN. */
typedef struct __attribute__((aligned(16))) _SLIST_ENTRY {
    struct _SLIST_ENTRY *Next;
} SLIST_ENTRY;
typedef struct _SLIST_HEADER {
    SLIST_ENTRY Next;
    WORD Depth, Sequence;
    volatile uint32_t lock;
} SLIST_HEADER;
static inline void wine_heap_slist_lock(SLIST_HEADER *l) {
    while (__atomic_exchange_n(&l->lock, 1, __ATOMIC_ACQUIRE)) {
    }
}
static inline void wine_heap_slist_unlock(SLIST_HEADER *l) { __atomic_store_n(&l->lock, 0, __ATOMIC_RELEASE); }
static inline void wine_heap_slist_init(SLIST_HEADER *list) {
    list->Next.Next = 0;
    list->Depth = list->Sequence = 0;
    list->lock = 0;
}
static inline WORD wine_heap_slist_depth(SLIST_HEADER *list) { return list->Depth; }
static inline SLIST_ENTRY *wine_heap_slist_push(SLIST_HEADER *list, SLIST_ENTRY *entry) {
    wine_heap_slist_lock(list);
    SLIST_ENTRY *old = list->Next.Next;
    entry->Next = old;
    list->Next.Next = entry;
    list->Depth++;
    list->Sequence++;
    wine_heap_slist_unlock(list);
    return old;
}
static inline SLIST_ENTRY *wine_heap_slist_pop(SLIST_HEADER *list) {
    wine_heap_slist_lock(list);
    SLIST_ENTRY *entry = list->Next.Next;
    if (entry) {
        list->Next.Next = entry->Next;
        list->Depth--;
        list->Sequence++;
    }
    wine_heap_slist_unlock(list);
    return entry;
}
#endif
#define RtlInitializeSListHead(l) wine_heap_slist_init(l)
#define RtlQueryDepthSList(l) wine_heap_slist_depth(l)
#define RtlInterlockedPushEntrySList(l, e) wine_heap_slist_push(l, e)
#define RtlInterlockedPopEntrySList(l) wine_heap_slist_pop(l)

/* Virtual memory: Wine passes SIZE_T sizes; the core's NT services take
 * ULONG (the same type on i386; the host model narrows explicitly). */
NTSTATUS W32API NtAllocateVirtualMemory(void *, void **, ULONG, ULONG *, ULONG, ULONG);
NTSTATUS W32API NtFreeVirtualMemory(void *, void **, ULONG *, ULONG);
static inline NTSTATUS wine_heap_vm_alloc(HANDLE process, void **base, ULONG_PTR zero_bits, SIZE_T *size,
                                          ULONG type, ULONG protect) {
    if (*size > 0xffffffffu || zero_bits > 0xffffffffu)
        return STATUS_NO_MEMORY;
    ULONG bytes = (ULONG)*size;
    /* The CiukiOS loader creates the process heap before it maps the EXE
     * (ldr/loader.c w32_ldr_start_process); NT maps the EXE first. Placing
     * the heap's new regions top-down keeps the low application region free
     * for EXE and DLL preferred bases (many titles of the era carry no
     * relocations), as the previous heap's runtime allocations did. */
    if (!*base)
        type |= 0x00100000; /* MEM_TOP_DOWN */
    NTSTATUS status = NtAllocateVirtualMemory(process, base, (ULONG)zero_bits, &bytes, type, protect);
    if (!status)
        *size = bytes;
    return status;
}
static inline NTSTATUS wine_heap_vm_free(HANDLE process, void **base, SIZE_T *size, ULONG type) {
    if (*size > 0xffffffffu)
        return STATUS_INVALID_PARAMETER;
    ULONG bytes = (ULONG)*size;
    NTSTATUS status = NtFreeVirtualMemory(process, base, &bytes, type);
    if (!status)
        *size = bytes;
    return status;
}
#define NtAllocateVirtualMemory(p, b, z, s, t, f) wine_heap_vm_alloc(p, b, z, s, t, f)
#define NtFreeVirtualMemory(p, b, s, t) wine_heap_vm_free(p, b, s, t)

/* Last error and status (Wine RtlSetLastWin32ErrorAndNtStatusFromNtStatus;
 * the core's TEB keeps LastErrorValue, not LastStatusValue). */
static inline void wine_heap_set_error(ULONG error) {
    struct w32_teb *teb = NtCurrentTeb();
    if (teb)
        teb->LastErrorValue = error;
}
#define RtlSetLastWin32ErrorAndNtStatusFromNtStatus(s) wine_heap_set_error(RtlNtStatusToDosError(s))
#define SetLastError(e) wine_heap_set_error(e)
#define DbgPrint(...) ((void)0)
#define DbgBreakPoint() ((void)0)

/* Critical sections. Wine's winnt.h types DebugInfo as
 * PRTL_CRITICAL_SECTION_DEBUG (heap.c names its sections through
 * DebugInfo->Spare[0]); the core's base.h keeps it void *. The heap's
 * section is the same object seen through Wine's field types; the core's
 * functions receive it unchanged. The process heap's section is initialized
 * by hand in RtlCreateHeap (static debug block); a private heap's here. */
struct wine_heap_cs;
typedef struct wine_heap_cs_debug {
    WORD Type, CreatorBackTraceIndex;
    struct wine_heap_cs *CriticalSection;
    LIST_ENTRY ProcessLocksList;
    DWORD EntryCount, ContentionCount;
    DWORD_PTR Spare[2];
} wine_heap_cs_debug;
typedef struct wine_heap_cs {
    wine_heap_cs_debug *DebugInfo;
    volatile LONG LockCount;
    LONG RecursionCount;
    volatile ULONG OwningThread;
    void *LockSemaphore;
    ULONG SpinCount;
} wine_heap_cs;
_Static_assert(sizeof(wine_heap_cs) == sizeof(RTL_CRITICAL_SECTION) &&
                   offsetof(wine_heap_cs, SpinCount) == offsetof(RTL_CRITICAL_SECTION, SpinCount) &&
                   offsetof(wine_heap_cs, OwningThread) == offsetof(RTL_CRITICAL_SECTION, OwningThread),
               "the heap's view of RTL_CRITICAL_SECTION");
_Static_assert(sizeof(wine_heap_cs_debug) == sizeof(RTL_CRITICAL_SECTION_DEBUG) &&
                   offsetof(wine_heap_cs_debug, Spare) == offsetof(RTL_CRITICAL_SECTION_DEBUG, Spare),
               "the heap's view of RTL_CRITICAL_SECTION_DEBUG");
static void *wine_heap_debug_block(void);
static inline NTSTATUS wine_heap_cs_init(wine_heap_cs *cs, ULONG spin, ULONG flags) {
    NTSTATUS status = RtlInitializeCriticalSectionAndSpinCount((void *)cs, spin);
    if (!status && (flags & RTL_CRITICAL_SECTION_FLAG_FORCE_DEBUG_INFO))
        cs->DebugInfo = wine_heap_debug_block();
    if (!status && cs->DebugInfo)
        cs->DebugInfo->CriticalSection = cs;
    return status;
}
#define RTL_CRITICAL_SECTION wine_heap_cs
#define RTL_CRITICAL_SECTION_DEBUG wine_heap_cs_debug
#define RtlInitializeCriticalSectionEx(c, s, f) wine_heap_cs_init(c, s, f)
#define RtlEnterCriticalSection(c) RtlEnterCriticalSection((void *)(c))
#define RtlLeaveCriticalSection(c) RtlLeaveCriticalSection((void *)(c))
#define RtlDeleteCriticalSection(c) RtlDeleteCriticalSection((void *)(c))

/* Debug channels (wine/debug.h). */
static inline void wine_heap_dbg(const char *format, ...) { (void)format; }
static inline const char *wine_heap_dbg_sprintf(const char *format, ...) {
    (void)format;
    return "";
}
void wine_heap_err(const char *format, ...);
#define WINE_DEFAULT_DEBUG_CHANNEL(ch) struct wine_heap_channel_##ch
#define TRACE_ON(ch) 0
#define WARN_ON(ch) 0
#define TRACE(...) do { if (0) wine_heap_dbg(__VA_ARGS__); } while (0)
#define WARN(...) do { if (0) wine_heap_dbg(__VA_ARGS__); } while (0)
#define FIXME(...) do { if (0) wine_heap_dbg(__VA_ARGS__); } while (0)
#define ERR(...) wine_heap_err(__VA_ARGS__)
#define wine_dbg_sprintf wine_heap_dbg_sprintf

/* The file's exported functions, compiled under private names, with Wine
 * 10.0 winternl.h's prototypes. */
HANDLE WINAPI wine_RtlCreateHeap(ULONG, PVOID, SIZE_T, SIZE_T, PVOID, RTL_HEAP_PARAMETERS *);
HANDLE WINAPI wine_RtlDestroyHeap(HANDLE);
PVOID WINAPI wine_RtlAllocateHeap(HANDLE, ULONG, SIZE_T);
BOOLEAN WINAPI wine_RtlFreeHeap(HANDLE, ULONG, PVOID);
PVOID WINAPI wine_RtlReAllocateHeap(HANDLE, ULONG, PVOID, SIZE_T);
ULONG WINAPI wine_RtlCompactHeap(HANDLE, ULONG);
BOOLEAN WINAPI wine_RtlLockHeap(HANDLE);
BOOLEAN WINAPI wine_RtlUnlockHeap(HANDLE);
SIZE_T WINAPI wine_RtlSizeHeap(HANDLE, ULONG, const void *);
BOOLEAN WINAPI wine_RtlValidateHeap(HANDLE, ULONG, const void *);
NTSTATUS WINAPI wine_RtlWalkHeap(HANDLE, PVOID);
ULONG WINAPI wine_RtlGetProcessHeaps(ULONG, HANDLE *);
NTSTATUS WINAPI wine_RtlQueryHeapInformation(HANDLE, HEAP_INFORMATION_CLASS, PVOID, SIZE_T, SIZE_T *);
NTSTATUS WINAPI wine_RtlSetHeapInformation(HANDLE, HEAP_INFORMATION_CLASS, PVOID, SIZE_T);
BOOLEAN WINAPI wine_RtlGetUserInfoHeap(HANDLE, ULONG, PVOID, PVOID *, ULONG *);
BOOLEAN WINAPI wine_RtlSetUserValueHeap(HANDLE, ULONG, PVOID, PVOID);
BOOLEAN WINAPI wine_RtlSetUserFlagsHeap(HANDLE, ULONG, PVOID, ULONG, ULONG);
#define RtlCreateHeap wine_RtlCreateHeap
#define RtlDestroyHeap wine_RtlDestroyHeap
#define RtlAllocateHeap wine_RtlAllocateHeap
#define RtlFreeHeap wine_RtlFreeHeap
#define RtlReAllocateHeap wine_RtlReAllocateHeap
#define RtlCompactHeap wine_RtlCompactHeap
#define RtlLockHeap wine_RtlLockHeap
#define RtlUnlockHeap wine_RtlUnlockHeap
#define RtlSizeHeap wine_RtlSizeHeap
#define RtlValidateHeap wine_RtlValidateHeap
#define RtlWalkHeap wine_RtlWalkHeap
#define RtlGetProcessHeaps wine_RtlGetProcessHeaps
#define RtlQueryHeapInformation wine_RtlQueryHeapInformation
#define RtlSetHeapInformation wine_RtlSetHeapInformation
#define RtlGetUserInfoHeap wine_RtlGetUserInfoHeap
#define RtlSetUserValueHeap wine_RtlSetUserValueHeap
#define RtlSetUserFlagsHeap wine_RtlSetUserFlagsHeap
#endif
