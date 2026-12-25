/* NT native services reached by the reused Wine 10.0 upper DLLs (f5-20A).
 * Original implementation over the CiukiOS copied-record transport; the
 * semantics follow the Microsoft NT DDK/Win32 documentation of each call.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include <w32/ldr.h>
#include "xp_calls.h"
#include <w32/seh_try.h>
#include <ciuki/w32_core.h>
#define STATUS_INVALID_INFO_CLASS ((NTSTATUS)0xc0000003)
#define STATUS_INFO_LENGTH_MISMATCH ((NTSTATUS)0xc0000004)
#define STATUS_ACCESS_VIOLATION ((NTSTATUS)0xc0000005)
#define STATUS_INVALID_HANDLE ((NTSTATUS)0xc0000008)
#define STATUS_INVALID_PARAMETER_3 ((NTSTATUS)0xc00000f1)
#define STATUS_INVALID_PARAMETER_4 ((NTSTATUS)0xc00000f2)
#define W32_PTR(p) ((ULONG)(uintptr_t)(p))
uint64_t w32_divmod64(uint64_t, uint64_t, uint32_t);
int w32_nt_key_close(void *);
NTSTATUS w32_status_from_error(ULONG);
/* Transport result: negative errno-style codes from the copied-record gate,
 * otherwise an NTSTATUS. */
static NTSTATUS transport(int32_t s) {
    if (s < 0 && s >= -4095)
        return s == -12 ? STATUS_NO_MEMORY : s == -14 ? STATUS_ACCESS_VIOLATION
                                                       : STATUS_INVALID_PARAMETER;
    return s;
}
/* NT's native layout (24 bytes on i386, 48 on a native 64-bit host).
 * The transport itself contains only fixed-width fields, never host pointers. */
struct process_basic_information {
    NTSTATUS exit_status;
    void *peb;
    uintptr_t affinity;
    LONG base_priority;
    uintptr_t pid;
    uintptr_t parent;
};
_Static_assert(sizeof(struct process_basic_information) == (sizeof(void *) == 4 ? 24 : 48),
               "NT process basic information layout");
/* fx-w32user: VM_COUNTERS_EX (VM_COUNTERS is the record without
 * PrivateUsage): 48 and 44 bytes on i386, 96 and 88 on a 64-bit host. */
struct vm_counters {
    uintptr_t peak_virtual, virtual_size;
    ULONG page_faults;
    uintptr_t peak_working_set, working_set;
    uintptr_t quota_peak_paged, quota_paged, quota_peak_nonpaged, quota_nonpaged;
    uintptr_t pagefile, peak_pagefile, private_usage;
};
_Static_assert(sizeof(struct vm_counters) == (sizeof(void *) == 4 ? 48 : 96) &&
               __builtin_offsetof(struct vm_counters, private_usage) == (sizeof(void *) == 4 ? 44 : 88),
               "NT VM counters layout");
uint32_t w32_nt_resident_pages(uint32_t pid);   /* sysinfo.c: call 70 */
/* PROCESS_PRIOCLASS_* of PROCESS_PRIORITY_CLASS.PriorityClass (Wine 10.0
 * include/winternl.h): the Win32 class GetPriorityClass reports, or, for a
 * process that has ended, its NT base priority (IDLE 4, BELOW_NORMAL 6,
 * NORMAL 8, ABOVE_NORMAL 10, HIGH 13, REALTIME 24). */
static uint8_t priority_class(ULONG win32) {
    switch (win32) {
    case 0x40: return 1;    /* IDLE */
    case 0x80: return 3;    /* HIGH */
    case 0x100: return 4;   /* REALTIME */
    case 0x4000: return 5;  /* BELOW_NORMAL */
    case 0x8000: return 6;  /* ABOVE_NORMAL */
    default: return 2;      /* NORMAL */
    }
}
static uint8_t priority_from_base(LONG base) {
    return base == 4 ? 1 : base == 13 ? 3 : base == 24 ? 4 : base == 6 ? 5 : base == 10 ? 6 : 2;
}
/* Numeric-only compatibility record; native calls never set Win32 last error.
 * Shared with sysinfo.c (fx-gtasysinfo); the kernel keeps one record per
 * distinct site, class and status (diagnostics.c protect_note). */
#define information_note w32_nt_note
NTSTATUS w32_nt_note(const char *api, ULONG kind, NTSTATUS status) {
    char text[96]; unsigned n=0;
    while (api[n] && n<60) { text[n]=api[n]; n++; }
    const char tail[] = ":class-00000000:status-00000000";
    w32_copy(text+n,tail,sizeof(tail));
    for (unsigned i=0;i<8;i++) {
        text[n+7+i]="0123456789abcdef"[(kind>>(28-4*i))&15];
        text[n+23+i]="0123456789abcdef"[((ULONG)status>>(28-4*i))&15];
    }
    ULONG saved=NtCurrentTeb()->LastErrorValue;
    w32_diag("protect","ntdll.dll",text);
    NtCurrentTeb()->LastErrorValue=saved;
    return status;
}
static NTSTATUS process_call(void *process, struct ciuki_w32_system_args *a) {
    a->header=(struct ciuki_w32_header){1,sizeof(*a),W32_SYSTEM,0};
    a->handle=W32_PTR(process);
    NTSTATUS status=transport(w32_ciuki_call(a,sizeof(*a)));
    return status?status:w32_status_from_error(a->error);
}
/* NT catches parameter-copy faults in the system service, returning the actual
 * exception code (including guard/in-page faults). The general Wine-style
 * __EXCEPT_PAGE_FAULT helper intentionally catches only access violations;
 * keep this broader native-service guard private to these copies. */
struct information_frame {
    struct w32_try_frame try;
    volatile NTSTATUS status;
};
static LONG information_fault(struct w32_exception *record,struct w32_seh *frame,
        struct w32_context *context,struct w32_seh **dispatcher){
    (void)dispatcher;
    if(record->ExceptionFlags&(EXCEPTION_UNWINDING|EXCEPTION_EXIT_UNWIND|EXCEPTION_NESTED_CALL))
        return ExceptionContinueSearch;
    struct information_frame *f=(void *)frame;
    f->status=(NTSTATUS)record->ExceptionCode;
    NTSTATUS status=w32_unwind(frame,record,context);
    if(status)RtlRaiseStatus(status);
    w32_pop_frame(frame);
    __builtin_longjmp(f->try.jmp,1);
}
NTSTATUS w32_nt_copy(void *out,const void *data,ULONG bytes) {
    struct information_frame f={.try.frame.Handler=information_fault};
    if(__builtin_setjmp(f.try.jmp))return f.status;
    w32_push_frame(&f.try.frame);
    w32_copy(out,data,bytes);
    w32_pop_frame(&f.try.frame);
    return 0;
}
/* Touch one byte per covered page without changing its value. This is
 * only a preflight: the final copy can fault independently. */
NTSTATUS w32_nt_probe_write(void *out, ULONG bytes) {
    uintptr_t at = (uintptr_t)out;
    if (bytes && (!at || bytes - 1 > UINTPTR_MAX - at)) return STATUS_ACCESS_VIOLATION;
    while (bytes) {
        uint8_t saved;
        NTSTATUS s = w32_nt_copy(&saved, (void *)at, 1);
        if (!s) s = w32_nt_copy((void *)at, &saved, 1);
        if (s) return s;
        ULONG step = 4096 - (at & 4095);
        if (step >= bytes) break;
        at += step;
        bytes -= step;
    }
    return 0;
}
NTSTATUS W32API NT_SERVICE(NtQueryInformationProcess)(void *process, ULONG kind, void *out, ULONG bytes, ULONG *returned) {
    struct ciuki_w32_system_args a={.action=W32_S_PROCESS_BASIC};
    NTSTATUS status=0;
    ULONG length;
    switch (kind) {
    case 0: length=sizeof(struct process_basic_information); break;
    case 2: length=48; break; /* IO_COUNTERS: six ULONGLONGs (fx-w32user) */
    case 3: /* VM_COUNTERS or VM_COUNTERS_EX (fx-w32user) */
        length=bytes==sizeof(struct vm_counters)?bytes:__builtin_offsetof(struct vm_counters,private_usage);
        break;
    case 4: length=32; break; /* KERNEL_USER_TIMES: four LARGE_INTEGERs */
    case 7: case 26: case 30: length=sizeof(uintptr_t); break; /* 26: Wow64 (fx-w32user) */
    case 18: length=2; break; /* PROCESS_PRIORITY_CLASS, CHAR aligned (fx-w32user) */
    case 20: case 24: case 31: length=sizeof(ULONG); break; /* 24: SessionId (fx-w32user) */
    case 27: length=0; break; /* UNICODE_STRING followed by its string */
    default: return information_note("NtQueryInformationProcess",kind,STATUS_INVALID_INFO_CLASS);
    }
    /* Native XP fixed records have exact sizes (class 3 accepts both
     * counters records). On errors ReturnLength and the output stay
     * untouched (the debug-object status is the exception). */
    if (kind!=27 && bytes!=length) status=STATUS_INFO_LENGTH_MISMATCH;
    else if (kind!=27 && !out) status=STATUS_ACCESS_VIOLATION;
    else if (kind!=27 && kind!=18 && ((uintptr_t)out&3)) status=(NTSTATUS)0x80000002;
    else if ((status=process_call(process,&a))==0) {
        /* fx-w32user, Wine 10.0 dlls/ntdll/unix/process.c: IoCounters are
         * zeros (Wine's FIXME: no per-process I/O accounting here either);
         * VmCounters are the resident set call 70 measures, reported in
         * every size field as the class 5 records do (Wine's PrivateUsage
         * = PagefileUsage); PriorityClass is GetPriorityClass's class with
         * Foreground FALSE (Wine: not supported by the server); the session
         * is 0, as ProcessIdToSessionId reports; a 32-bit system has no
         * WOW64 process, so the Wow64 PEB is 0. */
        if (kind==2) {
            static const uint64_t zero[6];
            status=w32_nt_copy(out,zero,sizeof(zero));
        } else if (kind==3) {
            uintptr_t set=(uintptr_t)w32_nt_resident_pages(a.value)*4096u;
            struct vm_counters c;
            w32_fill(&c,0,sizeof(c));
            c.peak_virtual=c.virtual_size=c.peak_working_set=c.working_set=set;
            c.pagefile=c.peak_pagefile=c.private_usage=set;
            status=w32_nt_copy(out,&c,length);
        } else if (kind==18) {
            LONG base=(LONG)a.result;
            a=(struct ciuki_w32_system_args){.action=W32_S_QUERY_PRIORITY,.value=2};
            NTSTATUS live=process_call(process,&a);
            uint8_t value[2]={0,live==STATUS_INVALID_HANDLE?priority_from_base(base):priority_class(a.result)};
            status=live && live!=STATUS_INVALID_HANDLE?live:w32_nt_copy(out,value,2);
        } else if (kind==24 || kind==26) {
            uintptr_t zero=0;
            status=w32_nt_copy(out,&zero,length);
        } else if (kind==0) {
            struct process_basic_information info={.exit_status=(NTSTATUS)a.extra,
                .peb=(void *)(uintptr_t)a.high,.affinity=1,.base_priority=(LONG)a.result,
                .pid=a.value,.parent=a.low};
            status=w32_nt_copy(out,&info,sizeof(info));
        } else if (kind==7 || kind==30) {
            uintptr_t value=0;status=w32_nt_copy(out,&value,sizeof(value));
            if (!status && kind==30) status=(NTSTATUS)0xc0000353; /* STATUS_PORT_NOT_SET */
        } else if (kind==31) { ULONG value=1;status=w32_nt_copy(out,&value,4); } /* NoDebugInherit is clear */
        else {
            struct ciuki_w32_process_info info;
            a=(struct ciuki_w32_system_args){.action=W32_S_PROCESS_INFO,
                .low=W32_PTR(&info),.extra=sizeof(info)};
            status=process_call(process,&a);
            if (!status) {
                if (kind==4) status=w32_nt_copy(out,&info,32);
                else if (kind==20) status=w32_nt_copy(out,&info.handles,4);
                else {
                    unsigned chars=0;
                    while(chars<288&&info.image[chars])chars++;
                    length=sizeof(UNICODE_STRING)+2*(chars+1);
                    if (chars==288) status=STATUS_INVALID_PARAMETER;
                    else if (bytes<length) status=STATUS_INFO_LENGTH_MISMATCH;
                    else if (!out) status=STATUS_ACCESS_VIOLATION;
                    else if ((uintptr_t)out&3) status=(NTSTATUS)0x80000002;
                    else {
                        UNICODE_STRING name={.Length=(uint16_t)(2*chars),
                            .MaximumLength=(uint16_t)(2*(chars+1)),.Buffer=(WCHAR *)((UNICODE_STRING *)out+1)};
                        status=w32_nt_copy(out,&name,sizeof(name));
                        if(!status)status=w32_nt_copy(name.Buffer,info.image,2*(chars+1));
                    }
                }
            }
        }
        if (returned && (!status || status==(NTSTATUS)0xc0000353 ||
            (kind==27 && status==STATUS_INFO_LENGTH_MISMATCH))) {
            NTSTATUS fault=w32_nt_copy(returned,&length,4);if(fault)status=fault;
        }
    }
    return information_note("NtQueryInformationProcess",kind,status);
}
NTSTATUS W32API NT_SERVICE(NtSetInformationThread)(void *thread, ULONG kind, const void *data, ULONG bytes) {
    (void)data;
    NTSTATUS status;
    if (kind!=17) status=STATUS_INVALID_INFO_CLASS;
    else if (bytes) status=STATUS_INFO_LENGTH_MISMATCH;
    else {
        struct ciuki_w32_system_args a={.action=W32_S_THREAD_HIDE,
            .header={1,sizeof(a),W32_SYSTEM,0},.handle=W32_PTR(thread)};
        status=transport(w32_ciuki_call(&a,sizeof(a)));
        if (!status) status=w32_status_from_error(a.error);
    }
    return information_note("NtSetInformationThread",kind,status);
}
/* NtQuerySystemInformation: sysinfo.c (fx-gtasysinfo). */
NTSTATUS w32_status_from_error(ULONG e) {
    switch (e) {
    case 0: return 0;
    case 2: return (NTSTATUS)0xc0000034;
    case 3: return (NTSTATUS)0xc000003a;
    case 5: return (NTSTATUS)0xc0000022;
    case 6: return STATUS_INVALID_HANDLE;
    case 8: case 14: return STATUS_NO_MEMORY;
    case 87: return STATUS_INVALID_PARAMETER;
    case 998: return STATUS_ACCESS_VIOLATION;
    case 120: return STATUS_NOT_IMPLEMENTED;
    case 122: return STATUS_BUFFER_TOO_SMALL;
    case 1018: return (NTSTATUS)0xc000017c;
    default: return (NTSTATUS)0xc0000001;
    }
}
/* The VM services share the same in/out arguments. Validate every
 * destination before capturing the inputs or sending the VM request. */
static NTSTATUS capture_region(void **base, ULONG *size, ULONG *old, void **region, ULONG *bytes) {
    NTSTATUS s = w32_nt_probe_write(base, sizeof(*base));
    if (!s) s = w32_nt_probe_write(size, sizeof(*size));
    if (!s && old) s = w32_nt_probe_write(old, sizeof(*old));
    if (!s) s = w32_nt_copy(region, base, sizeof(*base));
    if (!s) s = w32_nt_copy(bytes, size, sizeof(*size));
    return s;
}
static NTSTATUS return_region(void **base, ULONG *size, ULONG start, ULONG bytes) {
    void *region = (void *)(uintptr_t)start;
    NTSTATUS s = w32_nt_copy(base, &region, sizeof(region));
    return s ? s : w32_nt_copy(size, &bytes, sizeof(bytes));
}
/* MEM_COMMIT/MEM_RESERVE in the calling process only; the kernel rounds the
 * region, so the returned base and size describe the pages it covers. */
NTSTATUS W32API NT_SERVICE(NtAllocateVirtualMemory)(void *process, void **base, ULONG zero_bits,
                                        ULONG *size, ULONG type, ULONG protect) {
    if (process != (void *)(intptr_t)-1)
        return STATUS_INVALID_HANDLE;
    if (!base || !size)
        return STATUS_ACCESS_VIOLATION;
    if (zero_bits)
        return STATUS_INVALID_PARAMETER_3;
    void *region;
    ULONG bytes;
    NTSTATUS s = capture_region(base, size, 0, &region, &bytes);
    if (s) return s;
    if (!bytes)
        return STATUS_INVALID_PARAMETER_4;
    ULONG wanted = W32_PTR(region);
    struct ciuki_w32_vm a = {.header = {1, sizeof(a), W32_VM_ALLOC, 0},
                             .address = wanted, .bytes = bytes, .flags = type,
                             .protect = protect};
    s = transport(w32_ciuki_call(&a, sizeof(a)));
    if (s)
        return s;
    uint64_t end = wanted ? (uint64_t)wanted + bytes : (uint64_t)a.address + bytes;
    end = (end + 4095) & ~(uint64_t)4095;
    return return_region(base, size, a.address, (ULONG)(end - a.address));
}
/* MEM_DECOMMIT/MEM_RELEASE in the calling process (fx-q3cpu: Wine 10.0's
 * heap decommits subheap tails and releases subheaps and large blocks).
 * MEM_RELEASE frees the whole reservation from its base and requires a zero
 * size, as NT does. The kernel reports no extent: a decommit returns the page
 * span it covered, a release the base it was given and a zero size. */
NTSTATUS W32API NT_SERVICE(NtFreeVirtualMemory)(void *process, void **base, ULONG *size, ULONG type) {
    if (process != (void *)(intptr_t)-1)
        return STATUS_INVALID_HANDLE;
    if (!base || !size)
        return STATUS_ACCESS_VIOLATION;
    if (type != W32_MEM_DECOMMIT && type != W32_MEM_RELEASE)
        return STATUS_INVALID_PARAMETER_4;
    void *region;
    ULONG bytes;
    NTSTATUS s = capture_region(base, size, 0, &region, &bytes);
    if (s) return s;
    ULONG address = W32_PTR(region);
    if (type == W32_MEM_RELEASE && bytes)
        return STATUS_INVALID_PARAMETER;
    struct ciuki_w32_vm a = {.header = {1, sizeof(a), W32_VM_FREE, 0},
                             .address = address, .bytes = bytes, .flags = type};
    s = transport(w32_ciuki_call(&a, sizeof(a)));
    if (s)
        return s;
    if (type == W32_MEM_DECOMMIT && bytes) {
        uint64_t end = ((uint64_t)address + bytes + 4095) & ~(uint64_t)4095;
        return return_region(base, size, address & ~4095u, (ULONG)(end - (address & ~4095u)));
    }
    return 0;
}
NTSTATUS W32API NT_SERVICE(NtProtectVirtualMemory)(void *process, void **base, ULONG *size,
                                                    ULONG protect, ULONG *old) {
    if (process != (void *)(intptr_t)-1) return STATUS_INVALID_HANDLE;
    if (!base || !size || !old) return STATUS_ACCESS_VIOLATION;
    void *region;
    ULONG bytes;
    NTSTATUS s = capture_region(base, size, old, &region, &bytes);
    if (s) return s;
    ULONG start = W32_PTR(region);
    if (!bytes || bytes > UINT32_MAX - start) return STATUS_INVALID_PARAMETER;
    struct ciuki_w32_vm a = {.header = {1, sizeof(a), W32_VM_PROTECT, 0},
                             .address = start, .bytes = bytes, .protect = protect};
    s = transport(w32_ciuki_call(&a, sizeof(a)));
    bytes = ((start & 4095u) + bytes + 4095u) & ~4095u;
    if (!s) s = return_region(base, size, start & ~4095u, bytes);
    if (!s) s = w32_nt_copy(old, &a.old_protect, sizeof(*old));
    return s;
}
NTSTATUS W32API NT_SERVICE(NtQueryVirtualMemory)(void *process, const void *base, ULONG kind,
                                                 void *out, ULONG bytes, ULONG *written) {
    if (kind) return STATUS_INVALID_INFO_CLASS;
    struct ciuki_w32_query a = {.header = {1, sizeof(a), W32_VM_QUERY, 0}, .address = W32_PTR(base)};
    if (bytes < sizeof(a.info)) return STATUS_INFO_LENGTH_MISMATCH;
    if (process != (void *)(intptr_t)-1) return STATUS_INVALID_HANDLE;
    if (!out) return STATUS_ACCESS_VIOLATION;
    ULONG length = sizeof(a.info);
    NTSTATUS s = w32_nt_probe_write(out, length);
    if (!s && written) s = w32_nt_probe_write(written, sizeof(*written));
    if (!s) s = transport(w32_ciuki_call(&a, sizeof(a)));
    if (!s) s = w32_nt_copy(out, &a.info, length);
    if (!s && written) s = w32_nt_copy(written, &length, sizeof(length));
    return s;
}
NTSTATUS W32API NT_SERVICE(NtFlushInstructionCache)(void *process, const void *address, ULONG bytes) {
    /* Wine virtual.c, coherent i386 instruction and data caches. */
    (void)process; (void)address; (void)bytes;
    __asm__ volatile("" ::: "memory");
    return 0;
}
NTSTATUS W32API NT_SERVICE(NtFlushWriteBuffer)(void) {
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return 0;
}
NTSTATUS W32API NT_SERVICE(NtQueryPerformanceCounter)(int64_t *value, int64_t *frequency) {
    if (!value) return STATUS_ACCESS_VIOLATION;
    struct ciuki_w32_counter a = {.header = {1, sizeof(a), W32_COUNTER, 0}};
    NTSTATUS s = w32_nt_probe_write(value, sizeof(*value));
    if (!s && frequency) s = w32_nt_probe_write(frequency, sizeof(*frequency));
    if (!s) s = transport(w32_ciuki_call(&a, sizeof(a)));
    if (!s) s = w32_nt_copy(value, &a.value_lo, 8);
    if (!s && frequency) s = w32_nt_copy(frequency, &a.frequency_lo, 8);
    return s;
}
static NTSTATUS change_object(void *handle, ULONG type, ULONG action, ULONG value, LONG *previous) {
    struct ciuki_w32_object_args a = {.header = {1, sizeof(a), W32_OBJECT, 0},
        .action = action, .type = type, .handle = W32_PTR(handle), .value = value};
    NTSTATUS s = previous ? w32_nt_probe_write(previous, sizeof(*previous)) : 0;
    if (s) return s;
    if (type == W32_OBJ_SEMAPHORE && (LONG)value <= 0) return STATUS_INVALID_PARAMETER;
    s = transport(w32_ciuki_call(&a, sizeof(a)));
    if (s) return s;
    if (a.error == W32_ERROR_NOT_OWNER) return (NTSTATUS)0xc0000046;
    if (a.error == W32_ERROR_TOO_MANY_POSTS) return (NTSTATUS)0xc0000047;
    if (a.error) return w32_status_from_error(a.error);
    return previous ? w32_nt_copy(previous, &a.result, sizeof(a.result)) : 0;
}
NTSTATUS W32API NT_SERVICE(NtSetEvent)(void *event, LONG *previous) {
    return change_object(event, W32_OBJ_EVENT, W32_OBJ_SET, 0, previous);
}
NTSTATUS W32API NT_SERVICE(NtResetEvent)(void *event, LONG *previous) {
    return change_object(event, W32_OBJ_EVENT, W32_OBJ_RESET, 0, previous);
}
NTSTATUS W32API NT_SERVICE(NtClearEvent)(void *event) {
    return change_object(event, W32_OBJ_EVENT, W32_OBJ_RESET, 0, 0);
}
NTSTATUS W32API NT_SERVICE(NtPulseEvent)(void *event, LONG *previous) {
    return change_object(event, W32_OBJ_EVENT, W32_OBJ_PULSE, 0, previous);
}
NTSTATUS W32API NT_SERVICE(NtReleaseMutant)(void *mutant, LONG *previous) {
    return change_object(mutant, W32_OBJ_MUTEX, W32_OBJ_RELEASE, 0, previous);
}
NTSTATUS W32API NT_SERVICE(NtReleaseSemaphore)(void *semaphore, LONG count, LONG *previous) {
    return change_object(semaphore, W32_OBJ_SEMAPHORE, W32_OBJ_RELEASE, count, previous);
}
NTSTATUS W32API NT_SERVICE(NtClose)(void *handle) {
    if (w32_nt_key_close(handle))
        return 0;
    struct ciuki_w32_object_args a = {.header = {1, sizeof(a), W32_OBJECT, 0},
                                      .action = W32_OBJ_CLOSE, .handle = W32_PTR(handle)};
    NTSTATUS s = transport(w32_ciuki_call(&a, sizeof(a)));
    return s ? s : w32_status_from_error(a.error);
}
NTSTATUS W32API NT_SERVICE(NtQuerySystemTime)(int64_t *out) {
    if (!out)
        return STATUS_ACCESS_VIOLATION;
    struct ciuki_w32_system_args a = {.header = {1, sizeof(a), W32_SYSTEM, 0}, .action = W32_S_TIME};
    NTSTATUS s = w32_nt_probe_write(out, sizeof(*out));
    if (!s) s = transport(w32_ciuki_call(&a, sizeof(a)));
    if (s)
        return s;
    int64_t value = (int64_t)(((uint64_t)a.high << 32) | a.low);
    return w32_nt_copy(out, &value, sizeof(value));
}
/* NT waits use signed 100 ns intervals, unlike the millisecond Win32
 * record. Round upward and split long waits rather than wrapping or
 * accidentally turning a finite interval into INFINITE. */
static void W32API native_apc(void *routine, ULONG argument, ULONG low, ULONG high) {
#ifndef W32_HOST_MODEL
    /* The same copied APC record serves one-argument Win32 callbacks and
     * three-argument native/I/O callbacks. Preserve the caller's ESP across
     * either stdcall cleanup convention, as KERNEL32's dispatcher does. */
    __asm__ volatile("movl %%esp,%%esi; pushl %3; pushl %2; pushl %1; call *%0; movl %%esi,%%esp"
        : : "m"(routine), "m"(argument), "m"(low), "m"(high)
        : "eax", "ecx", "edx", "esi", "memory", "cc");
#else
    ((void (*)(ULONG, ULONG, ULONG))routine)(argument, low, high);
#endif
    struct ciuki_w32_apc_args a = {.header = {1, sizeof(a), W32_APC, 0}, .action = W32_APC_RETURN};
    w32_ciuki_call(&a, sizeof(a));
    __builtin_trap(); /* APC_RETURN restores the interrupted user context. */
}
NTSTATUS W32API NT_SERVICE(NtYieldExecution)(void) {
    struct ciuki_w32_system_args a = {.header = {1, sizeof(a), W32_SYSTEM, 0}, .action = W32_S_YIELD};
    NTSTATUS s = transport(w32_ciuki_call(&a, sizeof(a)));
    return s ? s : w32_status_from_error(a.error);
}
static NTSTATUS native_wait(const ULONG *handles, ULONG count, BOOLEAN all, ULONG signal,
                            BOOLEAN alertable, const int64_t *timeout) {
    int64_t interval;
    if (timeout) {
        NTSTATUS s = w32_nt_copy(&interval, timeout, sizeof(interval));
        if (s) return s;
        timeout = &interval;
    }
    uint64_t remaining = ~(uint64_t)0;
    int absolute = timeout && *timeout >= 0;
    if (alertable) {
        struct ciuki_w32_apc_args a = {.header = {1, sizeof(a), W32_APC, 0},
            .action = W32_APC_REGISTER, .routine = W32_PTR(native_apc)};
        NTSTATUS s = transport(w32_ciuki_call(&a, sizeof(a)));
        if (s || a.error) return s ? s : w32_status_from_error(a.error);
    }
    if (timeout && !absolute) remaining = 0 - (uint64_t)*timeout;
    for (;;) {
        if (absolute) {
            int64_t now;
            NTSTATUS s = NT_SERVICE(NtQuerySystemTime)(&now);
            if (s) return s;
            remaining = now >= *timeout ? 0 : (uint64_t)*timeout - (uint64_t)now;
        }
        uint64_t ms = timeout ? w32_divmod64(remaining, 10000, 2) +
            (w32_divmod64(remaining, 10000, 3) != 0) : 0xffffffffu;
        ULONG slice = ms >= 0xfffffffeu && timeout ? 0xfffffffeu : (ULONG)ms;
        if (absolute && slice > 1000) slice = 1000;
        if (!count && !slice) {
            NTSTATUS s = NT_SERVICE(NtYieldExecution)();
            if (s) return s;
        }
        struct ciuki_w32_wait_args a = {.header = {1, sizeof(a), W32_WAIT, 0},
            .handles = W32_PTR(handles), .count = count, .all = all, .signal = signal,
            .timeout = slice, .alertable = !!alertable};
        signal = 0; /* Signal only on enrollment, even for a sliced absolute wait. */
        NTSTATUS s = transport(w32_ciuki_call(&a, sizeof(a)));
        if (s) return s;
        if (a.error) return w32_status_from_error(a.error);
        if (a.result != 258) return (NTSTATUS)a.result;
        if (!timeout) continue;
        if (ms <= slice) return count ? (NTSTATUS)258 : 0;
        if (!absolute) remaining -= (uint64_t)slice * 10000;
    }
}
NTSTATUS W32API NT_SERVICE(NtWaitForSingleObject)(void *handle, BOOLEAN alertable, const int64_t *timeout) {
    ULONG value = W32_PTR(handle);
    return native_wait(&value, 1, 0, 0, alertable, timeout);
}
NTSTATUS W32API NT_SERVICE(NtWaitForMultipleObjects)(ULONG count, const ULONG *handles, ULONG type,
                                                      BOOLEAN alertable, const int64_t *timeout) {
    if (!count || count > 64) return (NTSTATUS)0xc00000ef;
    if (type > 1) return STATUS_INVALID_PARAMETER_3;
    if (!handles) return STATUS_ACCESS_VIOLATION;
    /* Capture before native_wait can register an APC or start a sliced wait. */
    ULONG captured[64];
    NTSTATUS s = w32_nt_copy(captured, handles, count * sizeof(*handles));
    return s ? s : native_wait(captured, count, !type, 0, alertable, timeout);
}
NTSTATUS W32API NT_SERVICE(NtSignalAndWaitForSingleObject)(void *signal, void *handle,
                                                           BOOLEAN alertable, const int64_t *timeout) {
    if (!signal) return STATUS_INVALID_HANDLE;
    ULONG value = W32_PTR(handle);
    return native_wait(&value, 1, 0, W32_PTR(signal), alertable, timeout);
}
NTSTATUS W32API NT_SERVICE(NtDelayExecution)(BOOLEAN alertable, const int64_t *timeout) {
    if (!timeout) return STATUS_ACCESS_VIOLATION;
    return native_wait(0, 0, 0, 0, alertable, timeout);
}
/* 100 ns intervals from 1601-01-01 to 1970-01-01. */
#define EPOCH_1970 116444736000000000ull
#define EPOCH_1980 119600064000000000ull
void W32API RtlSecondsSince1970ToTime(ULONG seconds, int64_t *time) {
    *time = EPOCH_1970 + (uint64_t)seconds * 10000000;
}
void W32API RtlSecondsSince1980ToTime(ULONG seconds, int64_t *time) {
    *time = EPOCH_1980 + (uint64_t)seconds * 10000000;
}
BOOLEAN W32API RtlTimeToSecondsSince1970(const int64_t *time, ULONG *seconds) {
    if (!time || !seconds || *time < (int64_t)EPOCH_1970)
        return 0;
    uint64_t n = w32_divmod64((uint64_t)*time - EPOCH_1970, 10000000u, 2);
    if (n > 0xffffffffu)
        return 0;
    *seconds = (ULONG)n;
    return 1;
}
BOOLEAN W32API RtlTimeToSecondsSince1980(const int64_t *time, ULONG *seconds) {
    if (!time || *time < (int64_t)EPOCH_1980) return 0;
    int64_t adjusted = *time - (int64_t)(EPOCH_1980 - EPOCH_1970);
    return RtlTimeToSecondsSince1970(&adjusted, seconds);
}
/* Days from 1601-01-01 to the first day of year y (Gregorian). */
static ULONG days_before(ULONG y) {
    ULONG n = y - 1601;
    return n * 365 + n / 4 - n / 100 + n / 400;
}
static int64_t dos_time(uint16_t date, uint16_t time, ULONG hundredths) {
    static const uint16_t before[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    if (!date)
        return 0;
    ULONG year = 1980 + (date >> 9), month = (date >> 5) & 15, day = date & 31;
    if (month < 1 || month > 12 || !day)
        return 0;
    int leap = !(year % 4) && (year % 100 || !(year % 400));
    ULONG days = days_before(year) + before[month - 1] + (month > 2 && leap) + day - 1;
    uint64_t seconds = (uint64_t)days * 86400 + (time >> 11) * 3600u +
                       ((time >> 5) & 63) * 60u + (time & 31) * 2u;
    return (int64_t)(seconds * 10000000u + (uint64_t)hundredths * 100000u);
}
struct w32_io_status {
    NTSTATUS Status;
    ULONG Information;
};
static NTSTATUS file_record(struct ciuki_w32_file_args *a) {
    a->header = (struct ciuki_w32_header){1, sizeof(*a), W32_FILE, 0};
    NTSTATUS s = transport(w32_ciuki_call(a, sizeof(*a)));
    return s ? s : w32_status_from_error(a->error);
}
/* FileBasicInformation (4), FileStandardInformation (5) and
 * FilePositionInformation (14) over the open description; FAT keeps local
 * DOS timestamps (UTC in CiukiOS), the change time is the write time. */
NTSTATUS W32API NT_SERVICE(NtQueryInformationFile)(void *handle, struct w32_io_status *io, void *out,
                                       ULONG length, ULONG info_class) {
    ULONG needed = info_class == 4 ? 40 : info_class == 5 ? 24 : info_class == 14 ? 8 : 0;
    if (!needed)
        return STATUS_INVALID_INFO_CLASS;
    if (!io || !out)
        return STATUS_ACCESS_VIOLATION;
    if (length < needed)
        return STATUS_INFO_LENGTH_MISMATCH;
    NTSTATUS s = w32_nt_probe_write(io, sizeof(*io));
    if (!s) s = w32_nt_probe_write(out, needed);
    if (s) return s;
    uint8_t data[40];
    w32_fill(data, 0, sizeof(data));
    if (info_class == 14) {
        struct ciuki_w32_file_args a = {.action = W32_F_SEEK, .handle = W32_PTR(handle), .flags = 1};
        s = file_record(&a);
        if (!s) {
            w32_put32(data, a.low);
            w32_put32(data + 4, a.high);
        }
    } else {
        struct ciuki_w32_file_info f;
        struct ciuki_w32_file_args a = {.action = W32_F_STAT, .handle = W32_PTR(handle),
                                        .flags = W32_STAT_NATIVE,   /* fx-scrun: file-fail record */
                                        .buffer = W32_PTR(&f), .bytes = sizeof(f)};
        s = file_record(&a);
        if (!s && info_class == 4) {
            int64_t times[4] = {dos_time(f.create_date, f.create_time, f.create_tenths),
                                dos_time(f.access_date, 0, 0),
                                dos_time(f.write_date, f.write_time, 0),
                                dos_time(f.write_date, f.write_time, 0)};
            w32_copy(data, times, 32);
            w32_put32(data + 32, f.attributes);
        } else if (!s) {
            uint64_t size = ((uint64_t)f.size_high << 32) | f.size_low;
            uint64_t allocation = (size + 4095) & ~(uint64_t)4095;
            w32_copy(data, &allocation, 8);
            w32_copy(data + 8, &size, 8);
            w32_put32(data + 16, 1);
            data[21] = (f.attributes & 0x10) != 0;
        }
    }
    struct w32_io_status result = {s, s ? 0 : needed};
    NTSTATUS fault = w32_nt_copy(io, &result, sizeof(result));
    if (fault) return fault;
    return s ? s : w32_nt_copy(out, data, needed);
}
struct w32_bitmap {
    ULONG SizeOfBitMap;
    ULONG *Buffer;
};
void W32API RtlInitializeBitMap(struct w32_bitmap *map, ULONG *buffer, ULONG bits) {
    map->SizeOfBitMap = bits;
    map->Buffer = buffer;
}
static int range(const struct w32_bitmap *map, ULONG start, ULONG count) {
    return map && map->Buffer && count && start < map->SizeOfBitMap &&
           count <= map->SizeOfBitMap - start;
}
void W32API RtlSetBits(struct w32_bitmap *map, ULONG start, ULONG count) {
    if (!range(map, start, count))
        return;
    for (ULONG i = start; i < start + count; i++)
        map->Buffer[i / 32] |= 1u << (i % 32);
}
void W32API RtlClearBits(struct w32_bitmap *map, ULONG start, ULONG count) {
    if (range(map, start, count))
        for (ULONG i = start; i < start + count; i++)
            map->Buffer[i / 32] &= ~(1u << (i % 32));
}
void W32API RtlClearAllBits(struct w32_bitmap *map) {
    w32_fill(map->Buffer, 0, (map->SizeOfBitMap / 32 + !!(map->SizeOfBitMap % 32)) * 4);
}
void W32API RtlSetAllBits(struct w32_bitmap *map) {
    w32_fill(map->Buffer, 255, (map->SizeOfBitMap / 32 + !!(map->SizeOfBitMap % 32)) * 4);
}
ULONG W32API RtlNumberOfSetBits(const struct w32_bitmap *map) {
    ULONG total = 0;
    for (ULONG i = 0; i < map->SizeOfBitMap; i++)
        total += (map->Buffer[i / 32] >> (i % 32)) & 1;
    return total;
}
ULONG W32API RtlNumberOfClearBits(const struct w32_bitmap *map) {
    return map->SizeOfBitMap - RtlNumberOfSetBits(map);
}
/* Search from hint, then consider starts below hint. A run may straddle
 * hint, but it may never wrap around the end of the bitmap. */
static ULONG find_bits(const struct w32_bitmap *map, ULONG n, ULONG hint, unsigned set) {
    if (!map || n > map->SizeOfBitMap) return UINT32_MAX;
    ULONG size = map->SizeOfBitMap;
    if (hint >= size) hint = 0;
    if (!n) return hint & ~7u;
    for (unsigned pass = 0; pass <= !!hint; pass++) {
        ULONG end = pass && hint <= size - n ? hint + n - 1 : size;
        ULONG run = 0;
        for (ULONG i = pass ? 0 : hint; i < end; i++) {
            if (((map->Buffer[i / 32] >> (i % 32)) & 1u) != set) run = 0;
            else if (++run == n) return i + 1 - n;
        }
    }
    return UINT32_MAX;
}
ULONG W32API RtlFindSetBits(const struct w32_bitmap *map, ULONG n, ULONG hint) {
    return find_bits(map, n, hint, 1);
}
ULONG W32API RtlFindClearBits(const struct w32_bitmap *map, ULONG n, ULONG hint) {
    return find_bits(map, n, hint, 0);
}
ULONG W32API RtlFindClearBitsAndSet(struct w32_bitmap *map, ULONG n, ULONG hint) {
    ULONG i = RtlFindClearBits(map, n, hint);
    if (i != UINT32_MAX) RtlSetBits(map, i, n);
    return i;
}
ULONG W32API RtlFindSetBitsAndClear(struct w32_bitmap *map, ULONG n, ULONG hint) {
    ULONG i = RtlFindSetBits(map, n, hint);
    if (i != UINT32_MAX) RtlClearBits(map, i, n);
    return i;
}
int8_t W32API RtlFindLeastSignificantBit(uint64_t x) {
    return x ? __builtin_ctzll(x) : -1;
}
int8_t W32API RtlFindMostSignificantBit(uint64_t x) {
    return x ? 63 - __builtin_clzll(x) : -1;
}
ULONG W32API RtlUniform(ULONG *seed) {
    return *seed = w32_divmod64((uint64_t)*seed * 0x7fffffedu + 0x7fffffc3u, 0x7fffffffu, 3);
}
static BOOLEAN all(const struct w32_bitmap *map, ULONG start, ULONG count, int set) {
    if (!range(map, start, count))
        return 0;
    for (ULONG i = start; i < start + count; i++)
        if (!!(map->Buffer[i / 32] & (1u << (i % 32))) != set)
            return 0;
    return 1;
}
BOOLEAN W32API RtlAreBitsSet(const struct w32_bitmap *map, ULONG start, ULONG count) {
    return all(map, start, count, 1);
}
BOOLEAN W32API RtlAreBitsClear(const struct w32_bitmap *map, ULONG start, ULONG count) {
    return all(map, start, count, 0);
}
/* Park-Miller minimal standard generator (Schrage's method, 32-bit only):
 * results lie in [1, MAXLONG-1], inside the documented [0, MAXLONG-1]. */
ULONG W32API RtlRandom(ULONG *seed) {
    if (!seed)
        return 0;
    ULONG s = *seed % 0x7fffffffu;
    if (!s)
        s = 1;
    LONG t = (LONG)(16807u * (s % 127773u)) - (LONG)(2836u * (s / 127773u));
    if (t <= 0)
        t += 0x7fffffff;
    *seed = (ULONG)t;
    return (ULONG)t;
}
/* Mapped-file (not loaded) image: section table lookup by raw data size. */
const void *W32API RtlImageRvaToSection(const void *nt, void *base, ULONG rva) {
    (void)base;
    if (!nt) return 0;
    const uint8_t *headers = nt;
    ULONG count = w32_u16(headers + 6), optional = w32_u16(headers + 20);
    const uint8_t *table = headers + 24 + optional;
    for (ULONG i = 0; i < count; i++) {
        const uint8_t *s = table + i * 40;
        ULONG va = w32_u32(s + 12), raw = w32_u32(s + 16);
        if (rva >= va && rva - va < raw) return s;
    }
    return 0;
}
void *W32API RtlImageRvaToVa(const void *nt, void *base, ULONG rva, const void **last) {
    if (!nt || !base) return 0;
    const uint8_t *found = 0;
    if (last && *last) {
        const uint8_t *s = *last;
        ULONG va = w32_u32(s + 12), raw = w32_u32(s + 16);
        if (rva >= va && rva - va < raw)
            found = s;
    }
    if (!found) found = RtlImageRvaToSection(nt, base, rva);
    if (!found)
        return 0;
    if (last)
        *last = found;
    return (uint8_t *)base + (rva - w32_u32(found + 12)) + w32_u32(found + 20);
}
