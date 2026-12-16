/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#ifndef CIUKI_W32_NTDLL_H
#define CIUKI_W32_NTDLL_H
#include "services.h"
#include "teb_thread.h"
struct w32_exception {
    ULONG ExceptionCode, ExceptionFlags;
    struct w32_exception *ExceptionRecord;
    void *ExceptionAddress;
    ULONG NumberParameters, ExceptionInformation[15];
};
struct w32_float_save {
    ULONG ControlWord, StatusWord, TagWord, ErrorOffset, ErrorSelector;
    ULONG DataOffset, DataSelector;
    uint8_t RegisterArea[80];
    ULONG Cr0NpxState;
};
struct w32_context {
    ULONG ContextFlags, Dr0, Dr1, Dr2, Dr3, Dr6, Dr7;
    struct w32_float_save FloatSave;
    ULONG SegGs, SegFs, SegEs, SegDs;
    ULONG Edi, Esi, Ebx, Edx, Ecx, Eax, Ebp, Eip, SegCs, EFlags, Esp, SegSs;
    uint8_t ExtendedRegisters[512];
};
struct w32_seh;
typedef LONG (*w32_handler)(struct w32_exception *, struct w32_seh *, struct w32_context *,
                            struct w32_seh **);
struct w32_seh {
    struct w32_seh *Prev;
    w32_handler Handler;
};
enum {
    ExceptionContinueExecution,
    ExceptionContinueSearch,
    ExceptionNestedException,
    ExceptionCollidedUnwind
};
enum {
    EXCEPTION_NONCONTINUABLE = 1,
    EXCEPTION_UNWINDING = 2,
    EXCEPTION_EXIT_UNWIND = 4,
    EXCEPTION_STACK_INVALID = 8,
    EXCEPTION_NESTED_CALL = 16,
    EXCEPTION_TARGET_UNWIND = 32,
    EXCEPTION_COLLIDED_UNWIND = 64
};
struct w32_tib {
    struct w32_seh *ExceptionList;
    void *StackBase, *StackLimit, *SubSystemTib, *FiberData, *ArbitraryUserPointer;
    struct w32_tib *Self;
};
struct w32_process_parameters {
    ULONG MaximumLength, Length, Flags, DebugFlags;
    void *ConsoleHandle;
    ULONG ConsoleFlags;
    void *StandardInput, *StandardOutput, *StandardError;
    struct {
        UNICODE_STRING DosPath;
        void *Handle;
    } CurrentDirectory;
    UNICODE_STRING DllPath, ImagePathName, CommandLine;
    WCHAR *Environment;
    ULONG StartingX, StartingY, CountX, CountY, CountCharsX, CountCharsY;
    ULONG FillAttribute, WindowFlags, ShowWindowFlags;
    UNICODE_STRING WindowTitle, DesktopInfo, ShellInfo, RuntimeData;
};
struct w32_peb_ldr {
    ULONG Length;
    BOOLEAN Initialized;
    uint8_t padding[3];
    void *SsHandle;
    LIST_ENTRY InLoadOrderModuleList, InMemoryOrderModuleList, InInitializationOrderModuleList;
    void *EntryInProgress;
};
/* NT 5.1 SP2/SP3 x86. The kernel supplies a page, with the initial heap
 * vector immediately after this record. Keep the final padding explicit
 * for ELF i386, whose default alignment for 64-bit integers is four. */
struct w32_peb {
    BOOLEAN InheritedAddressSpace, ReadImageFileExecOptions, BeingDebugged, padding;
    void *Mutant, *ImageBaseAddress;
    struct w32_peb_ldr *Ldr;
    struct w32_process_parameters *ProcessParameters;
    void *SubSystemData, *ProcessHeap;
    RTL_CRITICAL_SECTION *FastPebLock;
    NTSTATUS (W32API *FastPebLockRoutine)(RTL_CRITICAL_SECTION *);
    NTSTATUS (W32API *FastPebUnlockRoutine)(RTL_CRITICAL_SECTION *);
    ULONG EnvironmentUpdateCount;
    void *KernelCallbackTable;
    ULONG SystemReserved, AtlThunkSListPtr32;
    void *FreeList;
    ULONG TlsExpansionCounter;
    void *TlsBitmap;
    ULONG TlsBitmapBits[2];
    void *ReadOnlySharedMemoryBase, *ReadOnlySharedMemoryHeap, **ReadOnlyStaticServerData;
    void *AnsiCodePageData, *OemCodePageData, *UnicodeCaseTableData;
    ULONG NumberOfProcessors, NtGlobalFlag, padding6c;
    int64_t CriticalSectionTimeout;
    ULONG HeapSegmentReserve, HeapSegmentCommit;
    ULONG HeapDeCommitTotalFreeThreshold, HeapDeCommitFreeBlockThreshold;
    ULONG NumberOfHeaps, MaximumNumberOfHeaps;
    void **ProcessHeaps;
    void *GdiSharedHandleTable, *ProcessStarterHelper;
    ULONG GdiDCAttributeList;
    RTL_CRITICAL_SECTION *LoaderLock;
    ULONG OSMajorVersion, OSMinorVersion;
    uint16_t OSBuildNumber, OSCSDVersion;
    ULONG OSPlatformId, ImageSubsystem, ImageSubsystemMajorVersion, ImageSubsystemMinorVersion;
    ULONG ImageProcessAffinityMask, GdiHandleBuffer[34];
    void (W32API *PostProcessInitRoutine)(void);
    void *TlsExpansionBitmap;
    ULONG TlsExpansionBitmapBits[32], SessionId;
    uint64_t AppCompatFlags, AppCompatFlagsUser;
    void *pShimData, *AppCompatInfo;
    UNICODE_STRING CSDVersion;
    void *ActivationContextData, *ProcessAssemblyStorageMap;
    void *SystemDefaultActivationContextData, *SystemAssemblyMap;
    ULONG MinimumStackCommit, padding20c;
};
struct w32_teb {
    struct w32_tib Tib;
    void *EnvironmentPointer;
    struct {
        void *UniqueProcess, *UniqueThread;
    } ClientId;
    void *ActiveRpcHandle, **ThreadLocalStoragePointer;
    struct w32_peb *ProcessEnvironmentBlock;
    ULONG LastErrorValue, CountOfOwnedCriticalSections;
    uint8_t reserved[0xb68 - 0x3c];
    /* fx-glfast: the fields NT reserves for its OpenGL client (Wine 10.0
     * include/winternl.h TEB: glReserved1[29] 0xb68, glReserved2 0xbdc,
     * glSectionInfo 0xbe0, glSection 0xbe4, glTable 0xbe8), zero in a new
     * thread. opengl32.dll alone uses them: glReserved1 holds the PE Mesa
     * build's thread-specific data (sdk/mesa/pe_threads.c: glapi's current
     * dispatch table and context, keys 0 and 1 of 29) and glTable the
     * calling thread's fast-call record (sdk/win32/opengl32/fast.h). Both
     * are read with literal fs: offsets; the asserts below keep any other
     * use of these bytes out. */
    void *glReserved1[29];
    void *glReserved2, *glSectionInfo, *glSection;
    void *glTable;
    uint8_t reserved_after_gl[0xe10 - 0xbec];
    void *TlsSlots[64];
    /* fx-inst-ikernel: the reused Wine DLLs address the NT 5.x TEB past the
     * TLS slots: TlsLinks 0xf10, ReservedForNtRpc 0xf1c (rpcrt4's per-thread
     * data), ReservedForOle 0xf80 (combase's), TlsExpansionSlots 0xf94. The
     * core's private extension began at 0xf10 and TLS generation words and
     * those pointers shared storage: after the TLS slot 3 of IKernel.exe's
     * C runtime was used, rpcrt4 found the generation word 1 where its
     * thread data pointer lives and faulted in its first outgoing call. The
     * extension now starts after the NT TEB's last page of fields. */
    uint8_t NtReserved[0xfa8 - 0xf10];
    /* fx-q3cpu: Wine 10.0 winternl.h TEB HeapVirtualAffinity (0xfa8), the
     * thread's Low Fragmentation Heap affinity slot (ntdll/heap.c); the
     * kernel's TEB pages start zeroed, so 0 means "not chosen yet". */
    ULONG HeapVirtualAffinity;
    uint8_t NtReserved2[0x1000 - 0xfac];
    /* Private core extension, outside the frozen Windows-compatible prefix. */
    ULONG CoreTlsGeneration[64];
    ULONG CoreSocketError;
    ULONG CoreFilterDepth, CoreDebugIndex;
    char CoreDebug[4][256];
};
#ifndef W32_HOST_MODEL
_Static_assert(sizeof(void *) == 4 && sizeof(UNICODE_STRING) == 8, "i386 ABI");
_Static_assert(offsetof(struct w32_teb, ProcessEnvironmentBlock) == 0x30, "TEB.PEB");
_Static_assert(offsetof(struct w32_teb, TlsSlots) == 0xe10, "TEB.TlsSlots");
_Static_assert(offsetof(struct w32_teb, glReserved1) == 0xb68, "TEB.glReserved1 (PE Mesa thread-specific data)");
_Static_assert(offsetof(struct w32_teb, glTable) == 0xbe8, "TEB.glTable (opengl32 fast-call record)");
_Static_assert(offsetof(struct w32_teb, CoreTlsGeneration) == 0x1000, "TEB private extension after the NT fields");
_Static_assert(offsetof(struct w32_teb, HeapVirtualAffinity) == 0xfa8, "TEB.HeapVirtualAffinity");
_Static_assert(offsetof(struct w32_peb, ProcessParameters) == 0x10, "PEB parameters");
_Static_assert(offsetof(struct w32_peb, ProcessHeap) == 0x18, "PEB heap");
_Static_assert(offsetof(struct w32_process_parameters, StandardOutput) == 0x1c, "process stdout");
_Static_assert(offsetof(struct w32_process_parameters, Environment) == 0x48, "process environment");
_Static_assert(sizeof(struct w32_teb) <= 8192, "TEB descriptor limit");
_Static_assert(offsetof(struct w32_teb, Tib.Self) == 0x18, "TEB.Self");
_Static_assert(offsetof(struct w32_teb, ClientId) == 0x20, "TEB.ClientId");
_Static_assert(offsetof(struct w32_teb, ClientId.UniqueThread) == W32_TEB_THREAD_ID,
               "TEB.ClientId.UniqueThread (teb_thread.h, USER/GDI inline locks)");
_Static_assert(offsetof(struct w32_teb, ThreadLocalStoragePointer) == 0x2c, "TEB.Tls");
_Static_assert(offsetof(struct w32_teb, LastErrorValue) == 0x34, "TEB.LastErrorValue");
_Static_assert(offsetof(struct w32_peb, BeingDebugged) == 2, "PEB.BeingDebugged");
_Static_assert(offsetof(struct w32_peb, ImageBaseAddress) == 8, "PEB.ImageBaseAddress");
_Static_assert(offsetof(struct w32_peb, Ldr) == 0x0c, "PEB.Ldr");
_Static_assert(offsetof(struct w32_peb, FastPebLock) == 0x1c, "PEB.FastPebLock");
_Static_assert(sizeof(struct w32_peb) == 0x210, "XP PEB");
_Static_assert(offsetof(struct w32_peb, NtGlobalFlag) == 0x68, "PEB.NtGlobalFlag");
_Static_assert(offsetof(struct w32_peb, NumberOfHeaps) == 0x88, "PEB.NumberOfHeaps");
_Static_assert(offsetof(struct w32_peb, MaximumNumberOfHeaps) == 0x8c, "PEB.MaximumNumberOfHeaps");
_Static_assert(offsetof(struct w32_peb, ProcessHeaps) == 0x90, "PEB.ProcessHeaps");
_Static_assert(offsetof(struct w32_peb, LoaderLock) == 0xa0, "PEB.LoaderLock");
_Static_assert(offsetof(struct w32_peb, OSMajorVersion) == 0xa4, "PEB.OSMajorVersion");
_Static_assert(offsetof(struct w32_peb, ImageSubsystem) == 0xb4, "PEB.ImageSubsystem");
_Static_assert(sizeof(struct w32_peb_ldr) == 0x28, "XP PEB_LDR_DATA");
_Static_assert(offsetof(struct w32_peb_ldr, EntryInProgress) == 0x24, "Ldr.EntryInProgress");
_Static_assert(offsetof(struct w32_peb_ldr, InMemoryOrderModuleList) == 0x14, "Ldr memory order");
_Static_assert(offsetof(struct w32_peb_ldr, InLoadOrderModuleList) == 0x0c, "PEB_LDR_DATA");
_Static_assert(offsetof(struct w32_peb_ldr, InInitializationOrderModuleList) == 0x1c,
               "PEB_LDR_DATA init order");
_Static_assert(offsetof(struct w32_process_parameters, CurrentDirectory) == 0x24,
               "process cwd");
_Static_assert(offsetof(struct w32_process_parameters, ImagePathName) == 0x38, "image path");
_Static_assert(offsetof(struct w32_process_parameters, CommandLine) == 0x40, "command line");
#endif
_Static_assert(offsetof(struct w32_context, Eip) == 184 && sizeof(struct w32_context) == 716,
               "CONTEXT");
static inline struct w32_teb *NtCurrentTeb(void) {
#ifdef W32_HOST_MODEL
    extern _Thread_local struct w32_teb *w32_model_teb;
    return w32_model_teb;
#else
    struct w32_teb *teb;
    __asm__ volatile("movl %%fs:0x18,%0" : "=r"(teb));
    return teb;
#endif
}
NTSTATUS W32API RtlInitializeCriticalSection(RTL_CRITICAL_SECTION *);
NTSTATUS W32API RtlInitializeCriticalSectionAndSpinCount(RTL_CRITICAL_SECTION *, ULONG);
NTSTATUS W32API RtlInitializeCriticalSectionEx(RTL_CRITICAL_SECTION *, ULONG, ULONG);
NTSTATUS W32API RtlDeleteCriticalSection(RTL_CRITICAL_SECTION *);
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *);
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *);
BOOLEAN W32API RtlTryEnterCriticalSection(RTL_CRITICAL_SECTION *);
enum {
    HEAP_NO_SERIALIZE = 1,
    HEAP_GENERATE_EXCEPTIONS = 4,
    HEAP_ZERO_MEMORY = 8,
    HEAP_REALLOC_IN_PLACE_ONLY = 16,
    HEAP_TAIL_CHECKING_ENABLED = 32,
    HEAP_FREE_CHECKING_ENABLED = 64,
    HEAP_GROWABLE = 2
};
void *W32API RtlCreateHeap(ULONG, void *, uint32_t, uint32_t, void *, void *);
void *W32API RtlDestroyHeap(void *);
void *W32API RtlAllocateHeap(void *, ULONG, uint32_t);
void *W32API RtlReAllocateHeap(void *, ULONG, void *, uint32_t);
BOOLEAN W32API RtlFreeHeap(void *, ULONG, void *);
uint32_t W32API RtlSizeHeap(void *, ULONG, const void *);
BOOLEAN W32API RtlValidateHeap(void *, ULONG, const void *);
BOOLEAN W32API RtlLockHeap(void *);
BOOLEAN W32API RtlUnlockHeap(void *);
/* RtlWalkHeap's entry: Wine 10.0's rtl_heap_entry (dlls/ntdll/heap.c), the
 * layout of PROCESS_HEAP_ENTRY (28 bytes on i386) with NT's flag values:
 * W32_HEAP_ENTRY_BUSY 1, _REGION 2, _BLOCK 0x10, _UNCOMMITTED 0x1000,
 * _COMMITTED 0x4000. kernel32 HeapWalk converts them to PROCESS_HEAP_*. */
struct w32_heap_entry {
    void *DataAddress;
    uintptr_t DataSize;
    uint8_t OverheadBytes, SegmentIndex;
    uint16_t Flags;
    union {
        struct {
            void *Handle;
            ULONG Reserved[3];
        } Block;
        struct {
            ULONG CommittedSize, UnCommittedSize;
            void *FirstEntry, *LastEntry;
        } Segment;
    } u;
};
enum {
    W32_HEAP_ENTRY_BUSY = 0x0001,
    W32_HEAP_ENTRY_REGION = 0x0002,
    W32_HEAP_ENTRY_BLOCK = 0x0010,
    W32_HEAP_ENTRY_UNCOMMITTED = 0x1000,
    W32_HEAP_ENTRY_COMMITTED = 0x4000
};
NTSTATUS W32API RtlWalkHeap(void *, struct w32_heap_entry *);
/* fx-q3cpu round 3: the other heap functions of Wine 10.0's heap.c, exported
 * as Windows' ntdll exports them (Wine 10.0 dlls/ntdll/ntdll.spec 543, 765,
 * 777, 937, 1014, 1040, 1041). SIZE_T is uintptr_t; info_class is
 * HEAP_INFORMATION_CLASS (HeapCompatibilityInformation 0,
 * HeapEnableTerminationOnCorruption 1). RtlGetProcessHeaps stores nothing
 * when `count` is smaller than the number of heaps it returns. */
ULONG W32API RtlCompactHeap(void *, ULONG);
ULONG W32API RtlGetProcessHeaps(ULONG, void **);
NTSTATUS W32API RtlQueryHeapInformation(void *, uint32_t, void *, uintptr_t, uintptr_t *);
NTSTATUS W32API RtlSetHeapInformation(void *, uint32_t, void *, uintptr_t);
BOOLEAN W32API RtlGetUserInfoHeap(void *, ULONG, void *, void **, ULONG *);
BOOLEAN W32API RtlSetUserValueHeap(void *, ULONG, void *, void *);
BOOLEAN W32API RtlSetUserFlagsHeap(void *, ULONG, void *, ULONG, ULONG);
/* The loader's thread exit returns the thread's LFH groups (heap.c). */
void w32_heap_thread_detach(void);
void W32API RtlInitAnsiString(ANSI_STRING *, const char *);
void W32API RtlInitUnicodeString(UNICODE_STRING *, const WCHAR *);
NTSTATUS W32API RtlAnsiStringToUnicodeString(UNICODE_STRING *, const ANSI_STRING *, BOOLEAN);
NTSTATUS W32API RtlUnicodeStringToAnsiString(ANSI_STRING *, const UNICODE_STRING *, BOOLEAN);
void W32API RtlFreeAnsiString(ANSI_STRING *);
void W32API RtlFreeUnicodeString(UNICODE_STRING *);
LONG W32API RtlCompareUnicodeString(const UNICODE_STRING *, const UNICODE_STRING *, BOOLEAN);
BOOLEAN W32API RtlEqualUnicodeString(const UNICODE_STRING *, const UNICODE_STRING *, BOOLEAN);
NTSTATUS W32API RtlAppendUnicodeStringToString(UNICODE_STRING *, const UNICODE_STRING *);
NTSTATUS W32API RtlUpcaseUnicodeString(UNICODE_STRING *, const UNICODE_STRING *, BOOLEAN);
WCHAR W32API RtlUpcaseUnicodeChar(WCHAR);
ULONG W32API RtlGetFullPathName_U(const WCHAR *, ULONG, WCHAR *, WCHAR **);
BOOLEAN W32API RtlDosPathNameToNtPathName_U(const WCHAR *, UNICODE_STRING *, WCHAR **, void *);
ULONG W32API RtlNtStatusToDosError(NTSTATUS);
BOOLEAN W32API RtlDispatchException(struct w32_exception *, struct w32_context *);
NTSTATUS w32_dispatch_exception(struct w32_exception *, struct w32_context *);
NTSTATUS w32_dispatch_user_exception(struct w32_exception *, struct w32_context *);
NTSTATUS w32_unwind(struct w32_seh *, struct w32_exception *, struct w32_context *);
struct w32_exception_pointers {
    struct w32_exception *ExceptionRecord;
    struct w32_context *ContextRecord;
};
typedef LONG(W32API *w32_top_filter)(struct w32_exception_pointers *);
w32_top_filter W32API SetUnhandledExceptionFilter(w32_top_filter);
LONG W32API UnhandledExceptionFilter(struct w32_exception_pointers *);
void W32API RtlCaptureContext(struct w32_context *);
void W32API RtlRaiseException(struct w32_exception *);
void W32API RaiseException(ULONG, ULONG, ULONG, const ULONG *);
W32_NORETURN void W32API RtlRaiseStatus(NTSTATUS);
void W32API RtlUnwind(void *, void *, struct w32_exception *, void *);
void W32API RtlFillMemory(void *, uint32_t, uint8_t);
void W32API RtlMoveMemory(void *, const void *, uint32_t);
void W32API RtlZeroMemory(void *, uint32_t);
struct w32_teb *W32API w32_current_teb(void);
void W32API KiUserExceptionDispatcher(struct w32_exception *, struct w32_context *);
void w32_stub_hit(volatile ULONG *, const char *, const char *);
/* f5-15C: CRT formatters NT NTDLL exports (cdecl; printf.c), and the ANSI
 * code page conversion of one unit they share with strings.c. */
#include <stdarg.h>
int _vsnprintf(char *, ULONG, const char *, va_list);
int _vsnwprintf(WCHAR *, ULONG, const WCHAR *, va_list);
WCHAR w32_ansi_decode(uint8_t);
uint8_t w32_ansi_encode(WCHAR);
#endif
