/* Exact NT/HAL union for the three UIU hashes, not the broad pack union.
 * Unsupported objects fault this adapter; optional absent files return NT
 * errors. No fallback success stubs. SPDX-License-Identifier: GPL-2.0-only */
#include "nt_services.h"
#include "user_memory.h"
#include <ciuki/kernel.h>
#include <ciuki/ledger.h>
#include "../../../sdk/private/system_ansi.h"
#include "../../../sdk/private/ndis_names.h"
#include "package.h"
/* code: a native user veneer (no trap) of code_bytes; a native body longer
 * than one 32-byte slot spans the following filler entries (name NULL).
 * patch: offset+1 of the byte receiving the entry's own operation number
 * when the native body traps back to the kernel (0: none). */
struct spec {
    const char *module,*name; enum ndis_abi abi; uint16_t bytes; unsigned args;
    const uint8_t *code; uint8_t code_bytes,patch;
};
/* fx-ndis round 19: native veneers, assembled with NASM 2.16 (listing in
 * docs/design/ndis-user-host.md). The 64-bit shift helpers are MSVC's
 * register-convention helpers (EDX:EAX value, CL count, result in EDX:EAX;
 * ReactOS 0.4.15 sdk/lib/crt/math/i386/allshl_asm.s, allshr_asm.s,
 * aullshr_asm.s). memcpy copies like memmove, as the MSVC/ntoskrnl i386 CRT
 * memcpy does (overlap-safe; DF restored before return). memset and strlen
 * are the CRT string instructions (DF clear per the ABI; the dispatcher's
 * CLD keeps it so for every callback). InterlockedExchange and
 * ExInterlockedAddLargeStatistic are the fastcall XCHG and LOCK ADD/ADC of
 * the Windows x86 kernel. Faults inside them are ordinary contained host
 * faults (user-mode page faults on driver-supplied pointers). */
static const uint8_t native_allshl[]={
    0x80,0xf9,0x40,0x73,0x15,0x80,0xf9,0x20,0x73,0x06,0x0f,0xa5,0xc2,0xd3,0xe0,0xc3, /* cmp cl,64;jae z;cmp cl,32;jae m;shld edx,eax,cl;shl eax,cl;ret */
    0x89,0xc2,0x31,0xc0,0x80,0xe1,0x1f,0xd3,0xe2,0xc3,                               /* m: mov edx,eax;xor eax,eax;and cl,31;shl edx,cl;ret */
    0x31,0xc0,0x31,0xd2,0xc3};                                                        /* z: xor eax,eax;xor edx,edx;ret */
static const uint8_t native_allshr[]={
    0x80,0xf9,0x40,0x73,0x0b,0x80,0xf9,0x20,0x73,0x08,0x0f,0xad,0xd0,0xd3,0xfa,0xc3, /* cmp cl,64;jae s;cmp cl,32;jae m;shrd eax,edx,cl;sar edx,cl;ret */
    0xb1,0x3f,                                                                        /* s: mov cl,63 (the sign in both halves) */
    0x89,0xd0,0xc1,0xfa,0x1f,0x80,0xe1,0x1f,0xd3,0xf8,0xc3};                          /* m: mov eax,edx;sar edx,31;and cl,31;sar eax,cl;ret */
static const uint8_t native_aullshr[]={
    0x80,0xf9,0x40,0x73,0x15,0x80,0xf9,0x20,0x73,0x06,0x0f,0xad,0xd0,0xd3,0xea,0xc3, /* cmp cl,64;jae z;cmp cl,32;jae m;shrd eax,edx,cl;shr edx,cl;ret */
    0x89,0xd0,0x31,0xd2,0x80,0xe1,0x1f,0xd3,0xe8,0xc3,                               /* m: mov eax,edx;xor edx,edx;and cl,31;shr eax,cl;ret */
    0x31,0xc0,0x31,0xd2,0xc3};                                                        /* z: xor eax,eax;xor edx,edx;ret */
static const uint8_t native_memcpy[]={
    0x56,0x57,0x8b,0x7c,0x24,0x0c,0x8b,0x74,0x24,0x10,0x8b,0x4c,0x24,0x14,           /* push esi;push edi;mov edi,[esp+12];mov esi,[esp+16];mov ecx,[esp+20] */
    0x89,0xf8,0x39,0xf7,0x76,0x0e,                                                    /* mov eax,edi;cmp edi,esi;jbe f */
    0x8d,0x74,0x0e,0xff,0x8d,0x7c,0x0f,0xff,0xfd,0xf3,0xa4,0xfc,0xeb,0x02,           /* lea esi,[esi+ecx-1];lea edi,[edi+ecx-1];std;rep movsb;cld;jmp d */
    0xf3,0xa4,                                                                        /* f: rep movsb */
    0x5f,0x5e,0xc3};                                                                  /* d: pop edi;pop esi;ret */
static const uint8_t native_memset[]={
    0x57,0x8b,0x7c,0x24,0x08,0x8b,0x44,0x24,0x0c,0x8b,0x4c,0x24,0x10,                /* push edi;mov edi,[esp+8];mov eax,[esp+12];mov ecx,[esp+16] */
    0x89,0xfa,0xf3,0xaa,0x89,0xd0,0x5f,0xc3};                                         /* mov edx,edi;rep stosb;mov eax,edx;pop edi;ret */
static const uint8_t native_strlen[]={
    0x57,0x8b,0x7c,0x24,0x08,0x31,0xc0,0x83,0xc9,0xff,0xf2,0xae,                     /* push edi;mov edi,[esp+8];xor eax,eax;or ecx,-1;repne scasb */
    0xf7,0xd1,0x49,0x89,0xc8,0x5f,0xc3};                                              /* not ecx;dec ecx;mov eax,ecx;pop edi;ret */
static const uint8_t native_exchange[]={0x89,0xd0,0x87,0x01,0xc3};                   /* mov eax,edx;xchg [ecx],eax;ret */
static const uint8_t native_add_statistic[]={0xf0,0x01,0x11,0xf0,0x83,0x51,0x04,0x00,0xc3}; /* lock add [ecx],edx;lock adc dword [ecx+4],0;ret */
/* ExDeleteNPagedLookasideList (ReactOS ntoskrnl/ex/lookas.c): pop every
 * entry and pass it to the list's own Free routine, which may be the
 * driver's. The kernel step pops one entry (EAX) and returns the list's Free
 * routine (EDX); the veneer calls it in the driver's context, then repeats;
 * EAX 0 ends the loop. */
static const uint8_t native_lookaside_delete[]={
    0x53,                                                                             /* push ebx */
    0x8d,0x4c,0x24,0x08,0x6a,0x00,0x5b,0xb8,0x09,0x00,0x44,0x4e,0xcd,0x80,           /* l: lea ecx,[esp+8];push byte op;pop ebx;mov eax,NDIS_USER_NT;int 80h */
    0x85,0xc0,0x74,0x05,0x50,0xff,0xd2,0xeb,0xe9,                                     /* test eax,eax;jz d;push eax;call edx;jmp l */
    0x5b,0xc2,0x04,0x00};                                                             /* d: pop ebx;ret 4 */
/* fx-ndis round 22 natives (NASM 2.16 listing in docs/design/ndis-user-host.md
 * "Round 22"). isdigit: the C locale's _DIGIT bit (4) for '0'-'9', 0 for
 * every other value (EOF included), as the ntoskrnl CRT's ctype table.
 * RtlCompareMemory: the number of leading bytes that match (ReactOS 0.4.15
 * sdk/lib/rtl/mem.c). InterlockedIncrement/Decrement: the Windows x86
 * kernel's fastcall LOCK XADD, returning the new value. */
static const uint8_t native_isdigit[]={
    0x8b,0x44,0x24,0x04,0x83,0xe8,0x30,0x83,0xf8,0x0a,0x19,0xc0,0x83,0xe0,0x04,0xc3}; /* mov eax,[esp+4];sub eax,48;cmp eax,10;sbb eax,eax;and eax,4;ret */
static const uint8_t native_compare_memory[]={
    0x56,0x57,0x8b,0x74,0x24,0x0c,0x8b,0x7c,0x24,0x10,0x8b,0x4c,0x24,0x14,           /* push esi;push edi;mov esi,[esp+12];mov edi,[esp+16];mov ecx,[esp+20] */
    0x89,0xca,0x31,0xc0,0xe3,0x09,0xf3,0xa6,0x89,0xd0,0x74,0x03,0x29,0xc8,0x48,      /* mov edx,ecx;xor eax,eax;jecxz o;repe cmpsb;mov eax,edx;je o;sub eax,ecx;dec eax */
    0x5f,0x5e,0xc2,0x0c,0x00};                                                        /* o: pop edi;pop esi;ret 12 */
static const uint8_t native_increment[]={0xb8,0x01,0x00,0x00,0x00,0xf0,0x0f,0xc1,0x01,0x40,0xc3}; /* mov eax,1;lock xadd [ecx],eax;inc eax;ret */
static const uint8_t native_decrement[]={0x83,0xc8,0xff,0xf0,0x0f,0xc1,0x01,0x48,0xc3};            /* or eax,-1;lock xadd [ecx],eax;dec eax;ret */
/* InterlockedCompareExchange(Destination ECX, Exchange EDX, Comperand on the
 * stack): the previous value, LOCK CMPXCHG, RET 4 (newer NVNRM.SYS). */
static const uint8_t native_compare_exchange[]={0x8b,0x44,0x24,0x04,0xf0,0x0f,0xb1,0x11,0xc2,0x04,0x00}; /* mov eax,[esp+4];lock cmpxchg [ecx],edx;ret 4 */
/* IofCallDriver (phase 0) and IofCompleteRequest (phase 2): the kernel walks
 * the IRP's stack (ReactOS 0.4.15 ntoskrnl/io/iomgr/irp.c IofCompleteRequest)
 * and, when a location's completion routine is due, returns EDX 1 with the
 * call (routine, DeviceObject, Irp, Context) written above the three
 * argument words; the veneer calls it in the driver's context and reports
 * its status (phase 1) until EDX is 0, EAX then holding the result. The
 * 28-byte frame: phase, the two fastcall arguments (or the routine's status
 * and the IRP), then the call. The operation number is a 32-bit immediate
 * (byte 22 patched): these entries lie above operation 127. */
#define NATIVE_IRP_LOOP(phase) { \
    0x53,0x83,0xec,0x1c,0xc7,0x04,0x24,phase,0x00,0x00,0x00,                          /* push ebx;sub esp,28;mov dword [esp],phase */ \
    0x89,0x4c,0x24,0x04,0x89,0x54,0x24,0x08,                                          /* mov [esp+4],ecx;mov [esp+8],edx */ \
    0x89,0xe1,0xbb,0x00,0x00,0x00,0x00,0xb8,0x09,0x00,0x44,0x4e,0xcd,0x80,            /* l: mov ecx,esp;mov ebx,op;mov eax,NDIS_USER_NT;int 80h */ \
    0x85,0xd2,0x74,0x1d,                                                              /* test edx,edx;jz d */ \
    0xff,0x74,0x24,0x18,0xff,0x74,0x24,0x18,0xff,0x74,0x24,0x18,0xff,0x54,0x24,0x18, /* push Context;push Irp;push DeviceObject;call routine */ \
    0x89,0x44,0x24,0x04,0xc7,0x04,0x24,0x01,0x00,0x00,0x00,0xeb,0xd1,                /* mov [esp+4],eax;mov dword [esp],1;jmp l */ \
    0x83,0xc4,0x1c,0x5b,0xc3}                                                         /* d: add esp,28;pop ebx;ret */
static const uint8_t native_call_driver[]=NATIVE_IRP_LOOP(0x00);
static const uint8_t native_complete_request[]=NATIVE_IRP_LOOP(0x02);
#undef NATIVE_IRP_LOOP
#define N(n,a,b,c) {"NTOSKRNL.EXE",n,a,b,c,0,0,0}
#define H(n,a,b,c) {"HAL.DLL",n,a,b,c,0,0,0}
#define NATIVE(m,n,a,b,c,code,patch) {m,n,a,b,c,code,sizeof(code),patch}
#define FILLER {0,0,NDIS_ABI_STDCALL,0,0,0,0,0}
static const struct spec specs[]={
    N("InterlockedPopEntrySList",NDIS_ABI_FASTCALL,0,1),
    N("InterlockedPushEntrySList",NDIS_ABI_FASTCALL,0,2),
    N("IoFreeMdl",NDIS_ABI_STDCALL,4,1),
    FILLER, /* round 22: IofCompleteRequest moved to the completion loop (operation 146) */
    N("KeBugCheckEx",NDIS_ABI_STDCALL,20,5),
    N("KeInitializeSpinLock",NDIS_ABI_STDCALL,4,1),
    N("KeQueryTimeIncrement",NDIS_ABI_STDCALL,0,0),
    N("KefAcquireSpinLockAtDpcLevel",NDIS_ABI_FASTCALL,0,1),
    N("KefReleaseSpinLockFromDpcLevel",NDIS_ABI_FASTCALL,0,1),
    N("MmMapLockedPagesSpecifyCache",NDIS_ABI_STDCALL,24,6),
    N("RtlAppendUnicodeStringToString",NDIS_ABI_STDCALL,8,2),
    N("RtlCopyUnicodeString",NDIS_ABI_STDCALL,8,2),
    N("RtlInitUnicodeString",NDIS_ABI_STDCALL,8,2),
    N("WRITE_REGISTER_UCHAR",NDIS_ABI_STDCALL,8,2),
    N("WRITE_REGISTER_ULONG",NDIS_ABI_STDCALL,8,2),
    N("WRITE_REGISTER_USHORT",NDIS_ABI_STDCALL,8,2),
    N("ZwClose",NDIS_ABI_STDCALL,4,1),
    N("ZwOpenFile",NDIS_ABI_STDCALL,24,6),
    N("_alldiv",NDIS_ABI_STDCALL,16,4),
    N("_allmul",NDIS_ABI_STDCALL,16,4),
    N("strncpy",NDIS_ABI_CDECL,0,3),
    H("KeGetCurrentIrql",NDIS_ABI_STDCALL,0,0),
    H("KeStallExecutionProcessor",NDIS_ABI_STDCALL,4,1),
    H("KfAcquireSpinLock",NDIS_ABI_FASTCALL,0,1),
    H("KfReleaseSpinLock",NDIS_ABI_FASTCALL,0,2),
    H("READ_PORT_UCHAR",NDIS_ABI_STDCALL,4,1),
    H("READ_PORT_ULONG",NDIS_ABI_STDCALL,4,1),
    H("READ_PORT_USHORT",NDIS_ABI_STDCALL,4,1),
    H("WRITE_PORT_UCHAR",NDIS_ABI_STDCALL,8,2),
    H("WRITE_PORT_ULONG",NDIS_ABI_STDCALL,8,2),
    H("WRITE_PORT_USHORT",NDIS_ABI_STDCALL,8,2),
    N("KeInitializeEvent",NDIS_ABI_STDCALL,12,3),
    N("KeSetEvent",NDIS_ABI_STDCALL,12,3),
    N("KeResetEvent",NDIS_ABI_STDCALL,4,1),
    N("KeWaitForSingleObject",NDIS_ABI_STDCALL,20,5),
    N("KeWaitForMultipleObjects",NDIS_ABI_STDCALL,32,8),
    N("KeInitializeSemaphore",NDIS_ABI_STDCALL,12,3),
    N("KeReleaseSemaphore",NDIS_ABI_STDCALL,16,4),
    H("KfRaiseIrql",NDIS_ABI_FASTCALL,0,1),
    H("KfLowerIrql",NDIS_ABI_FASTCALL,0,1),
    N("RtlEqualUnicodeString",NDIS_ABI_STDCALL,12,3),
    /* fx-ndis round 10: callback objects (\\Callback\\PowerState), object
     * references, bounded CRT helpers, firmware sections and power queries.
     * Appended so earlier operation numbers stay stable. */
    N("ExCreateCallback",NDIS_ABI_STDCALL,16,4),
    N("ExRegisterCallback",NDIS_ABI_STDCALL,12,3),
    N("ExUnregisterCallback",NDIS_ABI_STDCALL,4,1),
    N("ExNotifyCallback",NDIS_ABI_STDCALL,12,3),
    N("ObfReferenceObject",NDIS_ABI_FASTCALL,0,1),
    N("ObfDereferenceObject",NDIS_ABI_FASTCALL,0,1),
    N("strncmp",NDIS_ABI_CDECL,0,3),
    N("wcslen",NDIS_ABI_CDECL,0,1),
    N("ZwOpenSection",NDIS_ABI_STDCALL,12,3),
    N("ZwMapViewOfSection",NDIS_ABI_STDCALL,40,10),
    N("ZwUnmapViewOfSection",NDIS_ABI_STDCALL,8,2),
    N("ZwPowerInformation",NDIS_ABI_STDCALL,20,5),
    /* fx-ndis round 19 (operations 53-99): the exports the owner's pack
     * miniports import, Realtek Rtnic.sys's first (lead decision 5). */
    N("_allrem",NDIS_ABI_STDCALL,16,4),
    N("_aulldiv",NDIS_ABI_STDCALL,16,4),
    N("_aullrem",NDIS_ABI_STDCALL,16,4),
    NATIVE("NTOSKRNL.EXE","_allshl",NDIS_ABI_FASTCALL,0,0,native_allshl,0),
    NATIVE("NTOSKRNL.EXE","_allshr",NDIS_ABI_FASTCALL,0,0,native_allshr,0),
    NATIVE("NTOSKRNL.EXE","_aullshr",NDIS_ABI_FASTCALL,0,0,native_aullshr,0),
    N("ExAllocatePoolWithTag",NDIS_ABI_STDCALL,12,3),
    N("ExFreePool",NDIS_ABI_STDCALL,4,1),
    N("ExInitializeNPagedLookasideList",NDIS_ABI_STDCALL,28,7),
    NATIVE("NTOSKRNL.EXE","ExDeleteNPagedLookasideList",NDIS_ABI_STDCALL,4,1,native_lookaside_delete,7),
    N("ExInterlockedPopEntrySList",NDIS_ABI_FASTCALL,0,2),
    N("ExInterlockedPushEntrySList",NDIS_ABI_FASTCALL,4,2),
    N("KeQuerySystemTime",NDIS_ABI_STDCALL,4,1),
    N("KeQueryTickCount",NDIS_ABI_STDCALL,4,1),
    H("KeRaiseIrqlToDpcLevel",NDIS_ABI_STDCALL,0,0),
    H("KeLowerIrql",NDIS_ABI_STDCALL,4,1),
    H("KeQueryPerformanceCounter",NDIS_ABI_STDCALL,4,1),
    NATIVE("NTOSKRNL.EXE","memcpy",NDIS_ABI_CDECL,0,0,native_memcpy,0), FILLER,
    NATIVE("NTOSKRNL.EXE","memset",NDIS_ABI_CDECL,0,0,native_memset,0),
    NATIVE("NTOSKRNL.EXE","strlen",NDIS_ABI_CDECL,0,0,native_strlen,0),
    N("strrchr",NDIS_ABI_CDECL,0,2),
    N("strstr",NDIS_ABI_CDECL,0,2),
    N("wcscpy",NDIS_ABI_CDECL,0,2),
    N("wcsstr",NDIS_ABI_CDECL,0,2),
    N("atoi",NDIS_ABI_CDECL,0,1),
    N("strncat",NDIS_ABI_CDECL,0,3),
    N("_wcsupr",NDIS_ABI_CDECL,0,1),
    N("sprintf",NDIS_ABI_CDECL,0,2),
    N("_snprintf",NDIS_ABI_CDECL,0,3),
    N("_vsnprintf",NDIS_ABI_CDECL,0,4),
    N("DbgPrint",NDIS_ABI_CDECL,0,1),
    NATIVE("NTOSKRNL.EXE","InterlockedExchange",NDIS_ABI_FASTCALL,0,0,native_exchange,0),
    NATIVE("NTOSKRNL.EXE","ExInterlockedAddLargeStatistic",NDIS_ABI_FASTCALL,0,0,native_add_statistic,0),
    N("RtlInitAnsiString",NDIS_ABI_STDCALL,8,2),
    N("RtlAnsiStringToUnicodeString",NDIS_ABI_STDCALL,12,3),
    N("RtlUnicodeStringToAnsiString",NDIS_ABI_STDCALL,12,3),
    N("RtlFreeUnicodeString",NDIS_ABI_STDCALL,4,1),
    N("RtlUnicodeStringToInteger",NDIS_ABI_STDCALL,12,3),
    H("READ_PORT_BUFFER_UCHAR",NDIS_ABI_STDCALL,12,3),
    H("READ_PORT_BUFFER_USHORT",NDIS_ABI_STDCALL,12,3),
    H("READ_PORT_BUFFER_ULONG",NDIS_ABI_STDCALL,12,3),
    H("WRITE_PORT_BUFFER_UCHAR",NDIS_ABI_STDCALL,12,3),
    H("WRITE_PORT_BUFFER_USHORT",NDIS_ABI_STDCALL,12,3),
    H("WRITE_PORT_BUFFER_ULONG",NDIS_ABI_STDCALL,12,3),
    N("MmMapIoSpace",NDIS_ABI_STDCALL,16,4),
    N("MmUnmapIoSpace",NDIS_ABI_STDCALL,8,2),
    /* fx-ndis round 20 (operations 100-101): the WDM IRP path. */
    N("IoBuildSynchronousFsdRequest",NDIS_ABI_STDCALL,28,7),
    FILLER, /* round 22: IofCallDriver moved to the completion loop (operation 143) */
    N("ZwOpenKey",NDIS_ABI_STDCALL,12,3),
    N("ZwQueryValueKey",NDIS_ABI_STDCALL,24,6),
    N("MmAllocateContiguousMemorySpecifyCache",NDIS_ABI_STDCALL,32,8),
    N("MmFreeContiguousMemorySpecifyCache",NDIS_ABI_STDCALL,12,3),
    N("MmGetPhysicalAddress",NDIS_ABI_STDCALL,4,1),
    N("IoWMIRegistrationControl",NDIS_ABI_STDCALL,8,2),
    N("WmiQueryTraceInformation",NDIS_ABI_STDCALL,20,5),
    N("WmiTraceMessage",NDIS_ABI_CDECL,0,0),
    N("IoReleaseCancelSpinLock",NDIS_ABI_STDCALL,4,1),
    /* fx-ndis round 21 (operations 111-122): the IRP/PnP-notification
     * group, IoGetDeviceProperty and the error log. */
    N("KeClearEvent",NDIS_ABI_STDCALL,4,1),
    N("IoAllocateIrp",NDIS_ABI_STDCALL,8,2),
    N("IoFreeIrp",NDIS_ABI_STDCALL,4,1),
    N("IoCancelIrp",NDIS_ABI_STDCALL,4,1),
    N("IoBuildDeviceIoControlRequest",NDIS_ABI_STDCALL,36,9),
    N("IoGetRelatedDeviceObject",NDIS_ABI_STDCALL,4,1),
    N("ObReferenceObjectByHandle",NDIS_ABI_STDCALL,24,6),
    N("IoRegisterPlugPlayNotification",NDIS_ABI_STDCALL,28,7),
    N("IoUnregisterPlugPlayNotification",NDIS_ABI_STDCALL,4,1),
    N("IoGetDeviceProperty",NDIS_ABI_STDCALL,20,5),
    N("IoAllocateErrorLogEntry",NDIS_ABI_STDCALL,8,2),
    N("IoWriteErrorLogEntry",NDIS_ABI_STDCALL,4,1),
    /* fx-ndis round 22 (operations 123-150): NVIDIA nForce export drivers'
     * DPCs, timers, cancel lock and remove locks; CRT/RTL natives; the IRP
     * completion loop. */
    N("KeInitializeDpc",NDIS_ABI_STDCALL,12,3),
    N("KeInsertQueueDpc",NDIS_ABI_STDCALL,12,3),
    N("KeRemoveQueueDpc",NDIS_ABI_STDCALL,4,1),
    N("KeInitializeTimer",NDIS_ABI_STDCALL,4,1),
    N("KeInitializeTimerEx",NDIS_ABI_STDCALL,8,2),
    N("KeSetTimer",NDIS_ABI_STDCALL,16,4),
    N("KeSetTimerEx",NDIS_ABI_STDCALL,20,5),
    N("KeCancelTimer",NDIS_ABI_STDCALL,4,1),
    N("IoAcquireCancelSpinLock",NDIS_ABI_STDCALL,4,1),
    N("IoInitializeRemoveLockEx",NDIS_ABI_STDCALL,20,5),
    N("IoAcquireRemoveLockEx",NDIS_ABI_STDCALL,20,5),
    N("IoReleaseRemoveLockEx",NDIS_ABI_STDCALL,12,3),
    N("IoReleaseRemoveLockAndWaitEx",NDIS_ABI_STDCALL,12,3),
    NATIVE("NTOSKRNL.EXE","isdigit",NDIS_ABI_CDECL,0,0,native_isdigit,0),
    NATIVE("NTOSKRNL.EXE","memmove",NDIS_ABI_CDECL,0,0,native_memcpy,0), FILLER,
    NATIVE("NTOSKRNL.EXE","RtlCompareMemory",NDIS_ABI_STDCALL,12,0,native_compare_memory,0), FILLER,
    NATIVE("NTOSKRNL.EXE","InterlockedIncrement",NDIS_ABI_FASTCALL,0,0,native_increment,0),
    NATIVE("NTOSKRNL.EXE","InterlockedDecrement",NDIS_ABI_FASTCALL,0,0,native_decrement,0),
    NATIVE("NTOSKRNL.EXE","IofCallDriver",NDIS_ABI_FASTCALL,0,3,native_call_driver,23), FILLER, FILLER,
    NATIVE("NTOSKRNL.EXE","IofCompleteRequest",NDIS_ABI_FASTCALL,0,3,native_complete_request,23), FILLER, FILLER,
    N("KeQueryInterruptTime",NDIS_ABI_STDCALL,0,0),
    NATIVE("NTOSKRNL.EXE","InterlockedCompareExchange",NDIS_ABI_FASTCALL,4,0,native_compare_exchange,0)
};
#undef N
#undef H
#undef NATIVE
#undef FILLER
/* Operation numbers of the round 19 entries (spec indices). */
enum {
    OP_ALLREM=53, OP_AULLDIV, OP_AULLREM, OP_ALLSHL, OP_ALLSHR, OP_AULLSHR, OP_POOL_ALLOCATE, OP_POOL_FREE,
    OP_LOOKASIDE_INIT, OP_LOOKASIDE_DELETE, OP_EX_SLIST_POP, OP_EX_SLIST_PUSH, OP_SYSTEM_TIME, OP_TICK_COUNT,
    OP_RAISE_DPC, OP_LOWER_IRQL, OP_PERFORMANCE_COUNTER, OP_MEMCPY, OP_MEMCPY_FILLER, OP_MEMSET, OP_STRLEN,
    OP_STRRCHR, OP_STRSTR, OP_WCSCPY, OP_WCSSTR, OP_ATOI, OP_STRNCAT, OP_WCSUPR, OP_SPRINTF, OP_SNPRINTF,
    OP_VSNPRINTF, OP_DBGPRINT, OP_EXCHANGE, OP_ADD_STATISTIC, OP_INIT_ANSI, OP_ANSI_TO_UNICODE,
    OP_UNICODE_TO_ANSI, OP_FREE_UNICODE, OP_UNICODE_TO_INTEGER, OP_READ_PORT_BUFFER_UCHAR,
    OP_READ_PORT_BUFFER_USHORT, OP_READ_PORT_BUFFER_ULONG, OP_WRITE_PORT_BUFFER_UCHAR,
    OP_WRITE_PORT_BUFFER_USHORT, OP_WRITE_PORT_BUFFER_ULONG, OP_MAP_IO_SPACE, OP_UNMAP_IO_SPACE,
    OP_IO_BUILD_SYNCHRONOUS, OP_IOF_CALL_DRIVER, OP_ZW_OPEN_KEY, OP_ZW_QUERY_VALUE_KEY,
    OP_CONTIGUOUS_ALLOCATE, OP_CONTIGUOUS_FREE, OP_PHYSICAL_ADDRESS,
    OP_WMI_REGISTRATION, OP_WMI_QUERY_TRACE, OP_WMI_TRACE_MESSAGE, OP_RELEASE_CANCEL_LOCK,
    OP_KE_CLEAR_EVENT, OP_IO_ALLOCATE_IRP, OP_IO_FREE_IRP, OP_IO_CANCEL_IRP, OP_IO_BUILD_IOCTL,
    OP_IO_RELATED_DEVICE, OP_OB_REFERENCE_BY_HANDLE, OP_IO_REGISTER_PNP, OP_IO_UNREGISTER_PNP,
    OP_IO_DEVICE_PROPERTY, OP_IO_ALLOCATE_ERROR_LOG, OP_IO_WRITE_ERROR_LOG,
    OP_KE_INITIALIZE_DPC, OP_KE_INSERT_DPC, OP_KE_REMOVE_DPC, OP_KE_INITIALIZE_TIMER, OP_KE_INITIALIZE_TIMER_EX,
    OP_KE_SET_TIMER, OP_KE_SET_TIMER_EX, OP_KE_CANCEL_TIMER, OP_ACQUIRE_CANCEL_LOCK, OP_REMOVE_LOCK_INIT,
    OP_REMOVE_LOCK_ACQUIRE, OP_REMOVE_LOCK_RELEASE, OP_REMOVE_LOCK_RELEASE_WAIT, OP_ISDIGIT, OP_MEMMOVE,
    OP_MEMMOVE_FILLER, OP_COMPARE_MEMORY, OP_COMPARE_MEMORY_FILLER, OP_INTERLOCKED_INCREMENT,
    OP_INTERLOCKED_DECREMENT, OP_IRP_CALL, OP_IRP_CALL_FILLER1, OP_IRP_CALL_FILLER2, OP_IRP_COMPLETE,
    OP_IRP_COMPLETE_FILLER1, OP_IRP_COMPLETE_FILLER2, OP_KE_QUERY_INTERRUPT_TIME, OP_INTERLOCKED_COMPARE_EXCHANGE, OP_COUNT
};
_Static_assert(OP_COUNT==sizeof(specs)/sizeof(specs[0]),"round 19-20 operation numbers follow the spec table");
_Static_assert(OP_IO_BUILD_SYNCHRONOUS==100,"round 20 operations are appended");
_Static_assert(OP_KE_CLEAR_EVENT==111,"round 21 operations are appended");
_Static_assert(OP_KE_INITIALIZE_DPC==123 && OP_IRP_CALL==143 && OP_IRP_COMPLETE==146 && OP_COUNT==151,"round 22 operations are appended");
_Static_assert(NDIS_NT_EXPORTS==OP_COUNT+2,"one slot per spec entry plus KeTickCount and IoFileObjectType");
int ndis_nt_veneers(void *page,uint32_t bytes,uint32_t base,uint32_t tick,
                     struct ndis_user_export *out,unsigned capacity,unsigned *count)
{
    const unsigned functions=sizeof(specs)/sizeof(specs[0]);
    if(!page || !out || !count || capacity<functions+2 || bytes<functions*32 ||
       base<0x10000 || base>=0xc0000000 || bytes>0xc0000000-base || tick<0x10000 || tick>0xbffffff4) return 0;
    size_t total;const struct ndis_export *table=ndis_exports(&total);
    *count=0;
    for(unsigned i=0;i<functions;i++) {
        const struct spec *s=&specs[i];
        if(!s->name) continue; /* filler: the previous native body continues here */
        const struct ndis_export *e=ndis_export_find(table,total,s->module,s->name,0);
        if(!e || e->abi!=s->abi || e->stack_bytes!=s->bytes) return 0;
        if(!e->implemented) continue;
        uint8_t *p=(uint8_t *)page+i*32;unsigned n=0;
        if(s->code) {
            unsigned slots=(s->code_bytes+31u)/32u;
            /* push imm8 sign-extends: above 127 only a 32-bit immediate (round 22). */
            if(!s->code_bytes || i+slots>functions || (s->patch && (s->patch<2 || s->patch>s->code_bytes || i>255 ||
               (i>127 && s->code[s->patch-2]==0x6a)))) return 0;
            for(unsigned k=1;k<slots;k++) if(specs[i+k].name) return 0;
            memcpy(p,s->code,s->code_bytes);
            if(s->patch) p[s->patch-1]=(uint8_t)i; /* push imm8: the entry's own operation */
            out[(*count)++]=(struct ndis_user_export){e,base+i*32,s->code_bytes};
            continue;
        }
        p[n++]=0x53; /* push ebx */
        if(s->abi==NDIS_ABI_FASTCALL) { p[n++]=0x52;p[n++]=0x51;p[n++]=0x89;p[n++]=0xe1; }
        else { p[n++]=0x8d;p[n++]=0x4c;p[n++]=0x24;p[n++]=8; }
        p[n++]=0xbb;pe_put32(p+n,i);n+=4;
        p[n++]=0xb8;pe_put32(p+n,0x4e440009);n+=4;
        p[n++]=0xcd;p[n++]=0x80;
        if(s->abi==NDIS_ABI_FASTCALL) { p[n++]=0x83;p[n++]=0xc4;p[n++]=8; }
        p[n++]=0x5b;
        if(s->abi!=NDIS_ABI_CDECL && s->bytes) { p[n++]=0xc2;pe_put16(p+n,s->bytes);n+=2; }
        else p[n++]=0xc3;
        out[(*count)++]=(struct ndis_user_export){e,base+i*32,n};
    }
    const struct ndis_export *e=ndis_export_find(table,total,"NTOSKRNL.EXE","KeTickCount",0);
    if(!e || !e->implemented || e->kind!=NDIS_DATA) return 0;
    out[(*count)++]=(struct ndis_user_export){e,tick,12};
    /* fx-ndis round 21: IoFileObjectType (POBJECT_TYPE) at tick+16 in the
     * same read-only page, pointing at the OBJECT_TYPE record at tick+32
     * (ndis_nt_file_type; the runtime owner writes both). */
    e=ndis_export_find(table,total,"NTOSKRNL.EXE","IoFileObjectType",0);
    if(!e || !e->implemented || e->kind!=NDIS_DATA) return 0;
    out[(*count)++]=(struct ndis_user_export){e,tick+16,4};return 1;
}
static uint64_t fault(struct ndis_nt_services *s,const char *why)
{
    struct ndis_nt_runtime *r=s?s->runtime:0;
    if(r) ndis_host_stop(r->host,why,0,0,r->ops.now(r->ops.context)/10);
    return NDIS_NT_INVALID;
}
static int rd(struct ndis_nt_services *s,uint32_t at,void *out,uint32_t bytes)
{ return s->runtime->ops.read(s->runtime->ops.context,at,out,bytes); }
static int wr(struct ndis_nt_services *s,uint32_t at,const void *in,uint32_t bytes)
{ return s->runtime->ops.write(s->runtime->ops.context,at,in,bytes); }
static uint64_t divide(struct ndis_nt_services *s,uint64_t a,uint64_t b)
{
    if(!b || (a==0x8000000000000000ull && b==UINT64_MAX)) return fault(s,"nt-alldiv");
    bool neg=!!(a>>63)^!!(b>>63);if(a>>63) a=0-a;if(b>>63) b=0-b;
    uint64_t q=0,rem=0;
    for(unsigned bit=64;bit--;) {
        bool carry=!!(rem>>63);rem=(rem<<1)|((a>>bit)&1);
        if(carry || rem>=b) { rem-=b;q|=1ull<<bit; }
    }
    return neg?0-q:q;
}
/* ZwPowerInformation records (Microsoft CallNtPowerInformation levels 0, 1,
 * 4, 5 and 8; winnt.h SYSTEM_POWER_POLICY, SYSTEM_POWER_CAPABILITIES and
 * SYSTEM_BATTERY_STATE). Only cached provider facts and the settings the
 * console desktop reported are used; unknown battery values use the
 * BATTERY_UNKNOWN_* encodings. ReactOS NtPowerInformation for the input/size
 * statuses (it leaves levels 0, 1 and 8 unimplemented). */
#define NT_STATUS_NOT_IMPLEMENTED 0xc0000002u
#define NT_STATUS_BUFFER_TOO_SMALL 0xc0000023u
/* winnt.h (Wine; Microsoft POWER_ACTION_POLICY, SYSTEM_POWER_LEVEL). */
enum { NT_POWER_ACTION_NONE=0, NT_POWER_ACTION_SLEEP=2, NT_POWER_ACTION_HIBERNATE=3, NT_POWER_ACTION_SHUTDOWN_OFF=6 };
enum { NT_POWER_SYSTEM_UNSPECIFIED=0, NT_POWER_SYSTEM_SLEEPING1=2, NT_POWER_SYSTEM_HIBERNATE=5 };
#define NT_POWER_ACTION_QUERY_ALLOWED 0x1u
#define NT_POWER_ACTION_UI_ALLOWED 0x2u
#define NT_POWER_ACTION_OVERRIDE_APPS 0x4u
#define NT_POWER_ACTION_LOCK_CONSOLE 0x20000000u
#define NT_POWER_LEVEL_USER_NOTIFY_TEXT 0x1u
#define NT_POWER_LEVEL_USER_NOTIFY_SOUND 0x2u
#define NT_WINLOGON_LOCK_ON_SLEEP 0x1u
#define NT_DISCHARGE_POLICY_CRITICAL 0u
#define NT_DISCHARGE_POLICY_LOW 1u
void ndis_nt_power_defaults(const struct ndis_nt_power_facts *f,struct ciuki_power_policy2 *out)
{
    /* power_policy.c builtin[]: {standby, monitor, disks} per source. */
    static const uint32_t schemes[3][2][3]={{{1200,900,0},{1200,900,0}},{{1200,900,0},{300,120,0}},{{0,900,0},{0,900,0}}};
    unsigned k=f && f->batteries?1:f && f->apm?2:0;
    *out=(struct ciuki_power_policy2){.power_button=CIUKI_POWER_ACTION_SHUTDOWN,.lid=CIUKI_POWER_ACTION_NONE,
        .settings=CIUKI_POWER_SETTINGS_HIBERNATE,
        .low={1,10,CIUKI_POWER_ACTION_NONE,CIUKI_POWER_ALARM_MESSAGE},
        .critical={1,3,CIUKI_POWER_ACTION_STANDBY,CIUKI_POWER_ALARM_SOUND|CIUKI_POWER_ALARM_MESSAGE}};
    for(unsigned i=0;i<2;i++) {
        out->standby_seconds[i]=schemes[k][i][0];out->monitor_seconds[i]=schemes[k][i][1];out->disk_timeout[i]=schemes[k][i][2];
    }
}
static void put_action(uint8_t *at,uint32_t action,uint32_t flags,uint32_t event)
{ pe_put32(at,action);pe_put32(at+4,flags);pe_put32(at+8,event); }
/* A CiukiOS action as Windows' POWER_ACTION, with CiukiOS's fallback: an
 * unavailable Stand by or Hibernate shuts down (power_policy.c). */
static uint32_t nt_action(const struct ndis_nt_power_facts *f,bool hibernate,uint32_t action)
{
    if(action==CIUKI_POWER_ACTION_STANDBY) return f->standby?NT_POWER_ACTION_SLEEP:NT_POWER_ACTION_SHUTDOWN_OFF;
    if(action==CIUKI_POWER_ACTION_HIBERNATE) return hibernate?NT_POWER_ACTION_HIBERNATE:NT_POWER_ACTION_SHUTDOWN_OFF;
    return action==CIUKI_POWER_ACTION_SHUTDOWN?NT_POWER_ACTION_SHUTDOWN_OFF:NT_POWER_ACTION_NONE;
}
static uint32_t action_flags(uint32_t nt,bool password)
{
    uint32_t flags=nt?NT_POWER_ACTION_QUERY_ALLOWED|NT_POWER_ACTION_UI_ALLOWED:0;
    if(password && (nt==NT_POWER_ACTION_SLEEP || nt==NT_POWER_ACTION_HIBERNATE)) flags|=NT_POWER_ACTION_LOCK_CONSOLE;
    return flags;
}
static void policy_record(const struct ndis_nt_power_facts *f,unsigned source,uint8_t *out)
{
    struct ciuki_power_policy2 d;const struct ciuki_power_policy2 *p=&f->settings;
    if(!f->settings_valid) { ndis_nt_power_defaults(f,&d);p=&d; }
    bool hibernate=f->hibernate && (p->settings&CIUKI_POWER_SETTINGS_HIBERNATE);
    bool password=(p->settings&CIUKI_POWER_SETTINGS_PASSWORD)!=0;
    uint32_t sleepiest=hibernate?NT_POWER_SYSTEM_HIBERNATE:f->standby?NT_POWER_SYSTEM_SLEEPING1:NT_POWER_SYSTEM_UNSPECIFIED;
    uint32_t lightest=f->standby?NT_POWER_SYSTEM_SLEEPING1:sleepiest;
    pe_put32(out,1); /* Revision (powrprof's policy revision) */
    uint32_t a=nt_action(f,hibernate,p->power_button);put_action(out+4,a,action_flags(a,password),0);
    /* No sleep-button setting: a sleep key is a Stand by request (G11 PW-8). */
    a=f->standby?NT_POWER_ACTION_SLEEP:NT_POWER_ACTION_NONE;put_action(out+16,a,action_flags(a,password),0);
    a=nt_action(f,hibernate,p->lid);put_action(out+28,a,action_flags(a,password),0);
    pe_put32(out+40,NT_POWER_SYSTEM_UNSPECIFIED); /* LidOpenWake: no CiukiOS setting; firmware decides */
    /* Idle: the desktop's "System standby" timer, only while Stand by is available. */
    uint32_t idle=f->standby?p->standby_seconds[source]:0;
    a=idle?NT_POWER_ACTION_SLEEP:NT_POWER_ACTION_NONE;put_action(out+48,a,action_flags(a,password),0);
    pe_put32(out+60,idle);
    out[64]=0;out[65]=0; /* IdleSensitivity: input inactivity, no activity threshold; PO_THROTTLE_NONE */
    pe_put32(out+68,lightest);pe_put32(out+72,sleepiest);pe_put32(out+76,lightest);
    pe_put32(out+80,password?NT_WINLOGON_LOCK_ON_SLEEP:0);
    pe_put32(out+88,0);  /* DozeS4Timeout: no standby-to-hibernate timer */
    pe_put32(out+92,3);  /* BroadcastCapacityResolution: PBT_APMPOWERSTATUSCHANGE in 3 % steps (G11) */
    const struct ciuki_power_alarm_policy *alarm[2]={&p->critical,&p->low};
    for(unsigned i=0;i<2;i++) {
        uint8_t *level=out+96+(i==0?NT_DISCHARGE_POLICY_CRITICAL:NT_DISCHARGE_POLICY_LOW)*24;
        level[0]=alarm[i]->enabled!=0;pe_put32(level+4,alarm[i]->level);
        a=nt_action(f,hibernate,alarm[i]->action);
        put_action(level+8,a,(a?NT_POWER_ACTION_UI_ALLOWED:0)|(alarm[i]->flags&CIUKI_POWER_ALARM_FORCE?NT_POWER_ACTION_OVERRIDE_APPS:0),
                   (alarm[i]->flags&CIUKI_POWER_ALARM_MESSAGE?NT_POWER_LEVEL_USER_NOTIFY_TEXT:0)|
                   (alarm[i]->flags&CIUKI_POWER_ALARM_SOUND?NT_POWER_LEVEL_USER_NOTIFY_SOUND:0));
        pe_put32(level+20,a==NT_POWER_ACTION_SLEEP || a==NT_POWER_ACTION_HIBERNATE?lightest:NT_POWER_SYSTEM_UNSPECIFIED);
    }
    pe_put32(out+192,p->monitor_seconds[source]);
    pe_put32(out+212,p->disk_timeout[source]);
    out[217]=100;out[218]=100;out[219]=100; /* the processor is never throttled */
}
uint32_t ndis_nt_power_record(const struct ndis_nt_power_facts *f,uint32_t level,uint8_t out[NDIS_NT_POWER_RECORD],uint32_t *bytes)
{
    struct ndis_nt_power_facts none={.ac=1};if(!f) f=&none;
    for(unsigned i=0;i<NDIS_NT_POWER_RECORD;i++) out[i]=0;
    unsigned present=0;
    for(unsigned i=0;i<f->batteries && i<NDIS_NT_POWER_BATTERIES;i++) if(f->battery[i].present==1) present++;
    if(level==0 || level==1 || level==8) {
        /* Level 8 is the policy of the source in use: battery only when the
         * provider reports the AC line off (unknown is mains). */
        *bytes=NDIS_NT_POWER_RECORD;policy_record(f,level==8?(f->ac==0?1u:0u):level,out);return 0;
    }
    if(level==4) {
        *bytes=0x4c;
        out[0]=f->acpi;           /* PowerButtonPresent: ACPI fixed or control-method button */
        out[2]=f->lid;            /* LidPresent */
        out[3]=f->standby;        /* SystemS1: CiukiOS Stand by retains context */
        out[6]=f->hibernate;out[7]=f->soft_off; /* SystemS4, SystemS5 */
        out[8]=f->hibernate;      /* HiberFilePresent */
        out[11]=f->apm;           /* ApmPresent */
        out[0x1e]=present!=0;     /* SystemBatteriesPresent; BatteriesAreShortTerm FALSE */
        return 0;
    }
    if(level!=5) return NT_STATUS_NOT_IMPLEMENTED;
    *bytes=0x20;
    bool charging=false,discharging=false,capacity=present!=0,rate=present!=0,time=present!=0;
    uint32_t full=0,remaining=0,seconds=0;int64_t watts=0;
    for(unsigned i=0;i<f->batteries && i<NDIS_NT_POWER_BATTERIES;i++) {
        const __typeof__(f->battery[0]) *b=&f->battery[i];
        if(b->present!=1) continue;
        if(b->state<=0xff) { charging|=(b->state&2)!=0;discharging|=(b->state&1)!=0; }
        uint32_t scale=b->unit==0?1:b->unit==1 && b->voltage<UINT32_MAX?b->voltage:0;
        uint64_t f_mwh=(uint64_t)b->full*scale/(b->unit==1?1000:1),r_mwh=(uint64_t)b->remaining*scale/(b->unit==1?1000:1);
        if(b->unit==2) { f_mwh=100;r_mwh=b->remaining; } /* APM: percent only */
        if(!scale && b->unit!=2) capacity=false;
        if(b->full==UINT32_MAX || b->remaining==UINT32_MAX || f_mwh>UINT32_MAX || r_mwh>UINT32_MAX ||
           full>UINT32_MAX-f_mwh || remaining>UINT32_MAX-r_mwh) capacity=false;
        else { full+=(uint32_t)f_mwh;remaining+=(uint32_t)r_mwh; }
        if(b->unit!=0 || b->rate==UINT32_MAX) rate=false;
        else watts+=b->state<=0xff && (b->state&1)?-(int64_t)b->rate:(int64_t)b->rate;
        if(b->seconds==UINT32_MAX) time=false;else seconds+=b->seconds;
    }
    out[0]=f->ac==1 || (f->ac>2 && !present);   /* AcOnLine */
    out[1]=present!=0;out[2]=charging;out[3]=discharging;
    uint32_t fields[6]={capacity?full:UINT32_MAX,capacity?remaining:UINT32_MAX,
        rate && watts>=INT32_MIN && watts<=INT32_MAX?(uint32_t)(int32_t)watts:0x80000000u,
        time && out[3]?seconds:UINT32_MAX,0,0};
    for(unsigned i=0;i<6;i++) pe_put32(out+8+i*4,fields[i]);
    return 0;
}
static uint64_t power_information(struct ndis_nt_services *s,const uint32_t *a)
{
    if(s->runtime->host->irql) return fault(s,"nt-power-irql");
    struct ndis_nt_power_facts facts={.ac=1};uint8_t record[NDIS_NT_POWER_RECORD];uint32_t bytes=0;
    if(s->power && !s->power(s->context,&facts)) facts=(struct ndis_nt_power_facts){.ac=UINT32_MAX};
    uint32_t status=ndis_nt_power_record(&facts,a[0],record,&bytes);
    if(status) return status;
    /* Levels 0 and 1 with an input buffer set the system power policy
     * (CallNtPowerInformation); a driver changing the user's settings is
     * not implemented. Level 8 and the others take no input. */
    if((a[0]==0 || a[0]==1) && (a[1] || a[2])) return NT_STATUS_NOT_IMPLEMENTED;
    if(a[1] || a[2]) return NDIS_NT_INVALID;
    if(a[4]<bytes) return NT_STATUS_BUFFER_TOO_SMALL;
    return wr(s,a[3],record,bytes)?0:fault(s,"nt-power-output");
}
/* ZwOpenSection/ZwMapViewOfSection/ZwUnmapViewOfSection (Microsoft wdm
 * pages): the only named section is \\Device\\PhysicalMemory. Views are page
 * granular (offset rounded down, size rounded up and written back). Served:
 * firmware pages read-only, the host's own pool runs (its allocations and
 * common buffers) and its own device's memory BARs, read-only or read-write
 * as the protection and the section access allow. Other RAM is refused with
 * STATUS_ACCESS_DENIED and a record naming the driver and the range, so a
 * driver that needs more shows up in the log (lead decision, round 11). */
#define NT_STATUS_ACCESS_DENIED 0xc0000022u
#define NT_STATUS_OBJECT_NAME_NOT_FOUND 0xc0000034u
#define NT_STATUS_CONFLICTING_ADDRESSES 0xc0000018u
#define NT_STATUS_NOT_MAPPED_VIEW 0xc0000019u
#define NT_STATUS_INVALID_VIEW_SIZE 0xc000001fu
#define NT_STATUS_INVALID_PAGE_PROTECTION 0xc0000045u
#define NT_STATUS_SECTION_PROTECTION 0xc000004eu
#define NT_STATUS_INSUFFICIENT_RESOURCES 0xc000009au
#define NT_CURRENT_PROCESS 0xffffffffu
static int section_index(struct ndis_nt_services *s,uint32_t handle)
{ for(unsigned i=0;i<NDIS_NT_SECTIONS;i++) if(s->section[i].live && s->section[i].value==handle) return (int)i;return -1; }
static uint64_t open_section(struct ndis_nt_services *s,const uint32_t *a)
{
    static const char physical[]="\\Device\\PhysicalMemory";
    uint32_t oa[6];struct ndis_nt_string name;uint16_t text[sizeof(physical)-1];
    if(s->runtime->host->irql || !rd(s,a[2],oa,sizeof(oa))) return fault(s,"nt-section-open");
    if(oa[0]!=24 || (oa[3]&~0x7f2u)) return NDIS_NT_INVALID;
    if(oa[1]) return 0xc0000008u;
    if(!oa[2] || !rd(s,oa[2],&name,8) || (name.length&1) || name.length>name.maximum) return fault(s,"nt-section-name");
    bool match=name.length==2*(sizeof(physical)-1);
    if(match && !rd(s,name.buffer,text,name.length)) return fault(s,"nt-section-name");
    for(unsigned i=0;match && i<sizeof(physical)-1;i++) {
        unsigned x=text[i],y=(uint8_t)physical[i];
        if(oa[3]&0x40) { if(x>='a' && x<='z') x-=32;if(y>='a' && y<='z') y-=32; }
        if(x!=y) match=false;
    }
    if(!match) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    /* SECTION_QUERY/MAP_WRITE/MAP_READ/MAP_EXECUTE/EXTEND_SIZE, the standard
     * rights, MAXIMUM_ALLOWED and the generic rights (winnt.h); MAP_WRITE or
     * GENERIC_WRITE/ALL permit PAGE_READWRITE views of the served classes. */
    if(a[1]&~(0x1fu|0x1f0000u|0x02000000u|0xf0000000u)) return NT_STATUS_ACCESS_DENIED;
    unsigned slot=0;while(slot<NDIS_NT_SECTIONS && s->section[slot].live) slot++;
    if(slot==NDIS_NT_SECTIONS || s->next_handle==UINT32_MAX) return NT_STATUS_INSUFFICIENT_RESOURCES;
    uint32_t handle=s->next_handle+1;
    if(!wr(s,a[0],&handle,4)) return fault(s,"nt-section-output");
    s->next_handle=handle;s->section[slot].value=handle;s->section[slot].access=a[1];s->section[slot].live=true;return 0;
}
#define NT_SECTION_WRITE (0x2u|0x40000000u|0x10000000u|0x02000000u) /* MAP_WRITE, GENERIC_WRITE/ALL, MAXIMUM_ALLOWED */
/* First free page-aligned hole of the view space (views kept disjoint). */
static uint32_t view_address(const struct ndis_nt_services *s,uint32_t bytes)
{
    uint32_t at=NDIS_NT_VIEW_BASE;
    for(bool moved=true;moved;) {
        moved=false;
        for(unsigned i=0;i<NDIS_NT_VIEWS;i++) if(s->view[i].live && at<s->view[i].va+s->view[i].bytes && s->view[i].va<at+bytes)
            { at=s->view[i].va+s->view[i].bytes;moved=true; }
        if(at-NDIS_NT_VIEW_BASE>NDIS_NT_VIEW_SPACE-bytes) return 0;
    }
    return at;
}
/* Install a view of the page-aligned physical range at a free view address:
 * the host's own pool runs, firmware pages (never writable) or its own
 * device's memory BARs; anything else is refused and recorded. With
 * firmware_read_only, a firmware range is installed read-only even when the
 * caller asked for write access (MmMapIoSpace has no protection argument). */
static uint32_t view_install(struct ndis_nt_services *s,uint32_t first,uint32_t bytes,bool write,bool firmware_read_only,uint32_t *out)
{
    unsigned slot=0;while(slot<NDIS_NT_VIEWS && s->view[slot].live) slot++;
    uint32_t va=slot<NDIS_NT_VIEWS?view_address(s,bytes):0;
    if(!va) return NT_STATUS_INSUFFICIENT_RESOURCES;
    int run=ndis_nt_pool_run_of(s->runtime,first,bytes);
    unsigned kind=run>=0?NDIS_NT_VIEW_POOL:s->classify?s->classify(s->context,first,bytes):NDIS_NT_VIEW_NONE;
    if(kind==NDIS_NT_VIEW_FIRMWARE && firmware_read_only) write=false;
    if(kind==NDIS_NT_VIEW_NONE || (kind==NDIS_NT_VIEW_FIRMWARE && write) || !s->install ||
       s->install(s->context,kind,first,bytes,va,write,true)) {
        if(s->refused) s->refused(s->context,first,bytes,write);
        return NT_STATUS_ACCESS_DENIED;
    }
    if(run>=0 && !ndis_nt_pool_view(s->runtime,(unsigned)run,true)) {
        (void)s->install(s->context,kind,first,bytes,va,write,false);return NT_STATUS_INSUFFICIENT_RESOURCES;
    }
    s->view[slot].va=va;s->view[slot].physical=first;s->view[slot].bytes=bytes;s->view[slot].kind=(uint8_t)kind;
    s->view[slot].run=run>=0?(uint32_t)run:UINT32_MAX;s->view[slot].write=write;s->view[slot].live=true;
    *out=va;return 0;
}
static int view_revoke(struct ndis_nt_services *s,unsigned i)
{
    if(!s->install || s->install(s->context,s->view[i].kind,s->view[i].physical,s->view[i].bytes,s->view[i].va,s->view[i].write,false))
        return 0;
    if(s->view[i].kind==NDIS_NT_VIEW_POOL && !ndis_nt_pool_view(s->runtime,s->view[i].run,false)) return 0;
    s->view[i].live=false;return 1;
}
static uint64_t map_section(struct ndis_nt_services *s,const uint32_t *a)
{
    uint32_t base,offset[2]={0,0},size;
    if(s->runtime->host->irql || !rd(s,a[2],&base,4) || (a[5] && !rd(s,a[5],offset,8)) || !rd(s,a[6],&size,4))
        return fault(s,"nt-section-map"); /* SectionOffset is optional: NULL maps from 0 */
    int section=section_index(s,a[0]);
    if(section<0 || a[1]!=NT_CURRENT_PROCESS) return 0xc0000008u;
    if(a[7]<1 || a[7]>2) return NDIS_NT_INVALID; /* ViewShare or ViewUnmap */
    uint32_t protect=a[9]&~0x200u; /* PAGE_NOCACHE follows the served class */
    if(protect!=0x02u && protect!=0x04u) return (protect&0xffu)==0x08u || (protect&0xffu)==0x40u?
        NT_STATUS_SECTION_PROTECTION:NT_STATUS_INVALID_PAGE_PROTECTION;
    bool write=protect==0x04u; /* PAGE_READWRITE needs map-read and map-write access */
    if(!(s->section[section].access&(0x4u|0x80000000u|0x10000000u|0x02000000u))) return NT_STATUS_ACCESS_DENIED;
    if(write && !(s->section[section].access&NT_SECTION_WRITE)) return NT_STATUS_ACCESS_DENIED;
    if(base) return NT_STATUS_CONFLICTING_ADDRESSES;
    if(!size) return NT_STATUS_INVALID_VIEW_SIZE;
    uint32_t delta=offset[0]&4095u,first=offset[0]-delta;
    if(offset[1] || size>NDIS_NT_VIEW_SPACE || delta+size>NDIS_NT_VIEW_SPACE) return NT_STATUS_INSUFFICIENT_RESOURCES;
    uint32_t bytes=(delta+size+4095u)&~4095u;
    if(bytes>UINT32_MAX-first) return NT_STATUS_INVALID_VIEW_SIZE;
    uint32_t va,status=view_install(s,first,bytes,write,false,&va);
    if(status) return status;
    offset[0]=first;
    if(!wr(s,a[2],&va,4) || (a[5] && !wr(s,a[5],offset,8)) || !wr(s,a[6],&bytes,4)) return fault(s,"nt-section-output");
    return 0;
}
static uint64_t unmap_section(struct ndis_nt_services *s,const uint32_t *a)
{
    if(s->runtime->host->irql) return fault(s,"nt-section-unmap");
    if(a[0]!=NT_CURRENT_PROCESS) return 0xc0000008u;
    for(unsigned i=0;i<NDIS_NT_VIEWS;i++) if(s->view[i].live && a[1]>=s->view[i].va && a[1]-s->view[i].va<s->view[i].bytes)
        return view_revoke(s,i)?0:fault(s,"nt-section-revoke");
    return NT_STATUS_NOT_MAPPED_VIEW;
}
/* MmMapIoSpace(PhysicalAddress, NumberOfBytes, CacheType) / MmUnmapIoSpace
 * (Microsoft wdm): the same served classes as \\Device\\PhysicalMemory
 * views, writable except firmware, at IRQL <= DISPATCH_LEVEL; the cache type
 * follows the served class (a BAR keeps its grant's attributes). NULL when
 * the range is not served (recorded) or lies above 4 GiB. */
static uint64_t map_io_space(struct ndis_nt_services *s,const uint32_t *a)
{
    if(s->runtime->host->irql>2) return fault(s,"nt-map-io-irql");
    uint32_t delta=a[0]&4095u,first=a[0]-delta;
    if(a[1] || !a[2] || a[2]>NDIS_NT_VIEW_SPACE || delta+a[2]>NDIS_NT_VIEW_SPACE) return 0;
    uint32_t bytes=(delta+a[2]+4095u)&~4095u,va;
    if(bytes>UINT32_MAX-first || view_install(s,first,bytes,true,true,&va)) return 0;
    return va+delta;
}
static uint64_t unmap_io_space(struct ndis_nt_services *s,const uint32_t *a)
{
    if(s->runtime->host->irql>2) return fault(s,"nt-unmap-io-irql");
    for(unsigned i=0;i<NDIS_NT_VIEWS;i++) if(s->view[i].live && a[0]>=s->view[i].va && a[0]-s->view[i].va<s->view[i].bytes)
        return a[1] && a[1]<=s->view[i].bytes-(a[0]-s->view[i].va) && view_revoke(s,i)?0:fault(s,"nt-unmap-io");
    return fault(s,"nt-unmap-io");
}
/* Bounded cdecl CRT helpers. MSVC strncmp compares unsigned bytes and stops
 * at the first difference, NUL or count; a comparison longer than the bound
 * is a contained fault, never a truncated answer. */
#define CRT_BOUND 65536u
static uint64_t crt_strncmp(struct ndis_nt_services *s,uint32_t left,uint32_t right,uint32_t count)
{
    for(uint32_t i=0;i<count;i++) {
        uint8_t x,y;
        if(i==CRT_BOUND || left>UINT32_MAX-i || right>UINT32_MAX-i ||
           !rd(s,left+i,&x,1) || !rd(s,right+i,&y,1)) return fault(s,"nt-strncmp-bounds");
        if(x!=y) return (uint32_t)((int32_t)x-(int32_t)y);
        if(!x) break;
    }
    return 0;
}
static uint64_t crt_wcslen(struct ndis_nt_services *s,uint32_t text)
{
    for(uint32_t i=0;i<CRT_BOUND;i++) {
        uint16_t c;
        if(text>UINT32_MAX-2*i || !rd(s,text+2*i,&c,2)) return fault(s,"nt-wcslen-bounds");
        if(!c) return i;
    }
    return fault(s,"nt-wcslen-bounds");
}
/* ---- fx-ndis round 19 services ------------------------------------- */
/* Unsigned 64-bit division by shift and subtract (no compiler helper in the
 * kernel). _aulldiv/_aullrem/_allrem: ReactOS 0.4.15
 * sdk/lib/crt/math/i386/aulldiv_asm.s, aullrem_asm.s, allrem_asm.s (the
 * remainder takes the dividend's sign); a zero divisor raises #DE on
 * Windows, here a contained fault. */
static uint64_t udivmod(uint64_t a,uint64_t b,uint64_t *remainder)
{
    uint64_t q=0,rem=0;
    for(unsigned bit=64;bit--;) {
        bool carry=!!(rem>>63);rem=(rem<<1)|((a>>bit)&1);
        if(carry || rem>=b) { rem-=b;q|=1ull<<bit; }
    }
    if(remainder) *remainder=rem;
    return q;
}
static uint64_t arith64(struct ndis_nt_services *s,unsigned op,uint64_t a,uint64_t b)
{
    if(!b) return fault(s,"nt-divide-by-zero");
    uint64_t rem;
    if(op==OP_AULLDIV) return udivmod(a,b,0);
    if(op==OP_AULLREM) { udivmod(a,b,&rem);return rem; }
    bool negative=!!(a>>63);
    udivmod(negative?0-a:a,(b>>63)?0-b:b,&rem);
    return negative?0-rem:rem;
}
/* SList push/pop on the 8-byte x86 SLIST_HEADER (Next, Depth, Sequence).
 * InterlockedPop/PushEntrySList need the header's natural 8-byte alignment
 * (CMPXCHG8B on Windows); the ExInterlocked forms work at any address
 * (ReactOS ntoskrnl/ex: the lock argument is unused). The trap is atomic
 * with respect to the driver's other contexts. */
static uint64_t slist(struct ndis_nt_services *s,uint32_t head,uint32_t entry,bool push,bool aligned)
{
    uint8_t header[8];uint32_t next;
    if((aligned && (head&7)) || !rd(s,head,header,8)) return fault(s,"nt-slist-header");
    uint32_t first=pe_u32(header);uint16_t depth=pe_u16(header+4),seq=pe_u16(header+6);
    if(push) {
        if(!entry || depth==65535 || !wr(s,entry,&first,4)) return fault(s,"nt-slist-push");
        next=entry;depth++;
    } else {
        if(!first) return 0;
        if(!depth || !rd(s,first,&next,4)) return fault(s,"nt-slist-pop");depth--;
    }
    pe_put32(header,next);pe_put16(header+4,depth);pe_put16(header+6,(uint16_t)(seq+1));
    if(!wr(s,head,header,8)) return fault(s,"nt-slist-write");return first;
}
/* ExAllocatePoolWithTag (wdm.h POOL_TYPE: BASE_POOL_TYPE_MASK 1 selects the
 * paged pool, CACHE_ALIGNED_POOL_TYPE_MASK 4 a cache-line start, 64 bytes
 * here (Pentium 4; Pentium III lines are 32), POOL_RAISE_IF_ALLOCATION_FAILURE
 * 16 raises, which no driver handles: a contained fault). A zero-byte
 * request returns a minimal allocation, as Windows does. */
static uint64_t pool_allocate(struct ndis_nt_services *s,uint32_t type,uint32_t bytes,uint32_t tag)
{
    uint32_t at=ndis_nt_pool_aligned(s->runtime,type&1u,bytes?bytes:1,tag,(type&4u)?64:8);
    if(!ndis_host_live(s->runtime->host)) return NDIS_NT_CANCELLED;
    if(!at && (type&16u)) return fault(s,"nt-pool-raise");
    return at;
}
/* ExInitializeNPagedLookasideList (ReactOS ntoskrnl/ex/lookas.c; x86
 * GENERAL_LOOKASIDE of sdk/include/xdk/extypes.h, no cache alignment for
 * drivers): Depth 4 (ExMinimumLookasideDepth), MaximumDepth 256, Type
 * NonPagedPool|Flags, Allocate/Free default to the ExAllocatePoolWithTag and
 * ExFreePool exports. The driver's DDK inlines allocate and free through the
 * header (ExAllocateFromNPagedLookasideList: ExInterlockedPopEntrySList, then
 * L.Allocate). Windows links the list into its balancer list; that list is
 * kernel-private here, so ListEntry is left an empty list head. The depth
 * stays at the minimum (ReactOS has no balancer either). */
#define LOOKASIDE_DEPTH 8
#define LOOKASIDE_TOTAL_FREES 20
#define LOOKASIDE_ALLOCATE 40
#define LOOKASIDE_FREE 44
#define LOOKASIDE_LIST_ENTRY 48
static uint64_t lookaside_init(struct ndis_nt_services *s,const uint32_t *a)
{
    if(s->runtime->host->irql>2 || !s->veneer_base) return fault(s,"nt-lookaside-init");
    uint8_t l[64]={0};
    pe_put16(l+LOOKASIDE_DEPTH,4);pe_put16(l+LOOKASIDE_DEPTH+2,256);
    pe_put32(l+28,a[3]);pe_put32(l+32,a[5]);pe_put32(l+36,a[4]);
    pe_put32(l+LOOKASIDE_ALLOCATE,a[1]?a[1]:s->veneer_base+OP_POOL_ALLOCATE*32);
    pe_put32(l+LOOKASIDE_FREE,a[2]?a[2]:s->veneer_base+OP_POOL_FREE*32);
    if(a[0]>UINT32_MAX-sizeof(l)) return fault(s,"nt-lookaside-init");
    pe_put32(l+LOOKASIDE_LIST_ENTRY,a[0]+LOOKASIDE_LIST_ENTRY);pe_put32(l+LOOKASIDE_LIST_ENTRY+4,a[0]+LOOKASIDE_LIST_ENTRY);
    return wr(s,a[0],l,sizeof(l))?0:fault(s,"nt-lookaside-init");
}
/* One step of ExDeleteNPagedLookasideList: the popped entry in EAX and the
 * list's Free routine in EDX, or 0 when the list is empty. */
static uint64_t lookaside_step(struct ndis_nt_services *s,uint32_t list)
{
    uint32_t free_routine;
    if(s->runtime->host->irql>2 || !rd(s,list+LOOKASIDE_FREE,&free_routine,4)) return fault(s,"nt-lookaside-delete");
    uint64_t entry=slist(s,list,0,false,false);
    if(!ndis_host_live(s->runtime->host) || !entry) return entry;
    return entry|(uint64_t)free_routine<<32;
}
/* KeQueryTickCount reads the same KSYSTEM_TIME the KeTickCount export maps
 * (High1Time/High2Time retried as Windows' KeQueryTickCount does); without a
 * tick page, the monotonic clock in KeQueryTimeIncrement units (1 ms). */
static uint64_t tick_count(struct ndis_nt_services *s,uint32_t out)
{
    uint32_t value[3]={0};
    if(s->tick_address) {
        for(unsigned i=0;;i++) {
            if(i==4 || !rd(s,s->tick_address,value,12)) return fault(s,"nt-tick-count");
            if(value[1]==value[2]) break;
        }
    } else {
        uint64_t ms=udivmod(s->runtime->ops.now(s->runtime->ops.context),10000,0);
        value[0]=(uint32_t)ms;value[1]=(uint32_t)(ms>>32);
    }
    return wr(s,out,value,8)?0:fault(s,"nt-tick-count");
}
static uint64_t system_time(struct ndis_nt_services *s,uint32_t out)
{
    struct ndis_nt_runtime *r=s->runtime;
    uint64_t now=r->ops.time_of_day?r->ops.time_of_day(r->ops.context):0;
    if(!now && r->ops.system_time) now=r->ops.system_time(r->ops.context);
    uint32_t value[2]={(uint32_t)now,(uint32_t)(now>>32)};
    return wr(s,out,value,8)?0:fault(s,"nt-system-time");
}
/* READ_PORT_BUFFER_* / WRITE_PORT_BUFFER_* (HAL; REP INSB/INSW/INSD and
 * OUTS on Windows): Count transfers of the port's width between the port
 * and the driver's buffer, each through the same port grant check as
 * READ_PORT_*; the buffer is moved in bounded chunks, so an unmapped part
 * ends the transfer with a contained fault. */
static uint64_t port_buffer(struct ndis_nt_services *s,unsigned width,bool write,uint32_t port,uint32_t buffer,uint32_t count)
{
    uint8_t chunk[256];
    for(uint32_t done=0;done<count;) {
        uint32_t take=count-done>sizeof(chunk)/width?(uint32_t)(sizeof(chunk)/width):count-done;
        uint32_t at=buffer+done*width;
        if((uint64_t)buffer+(uint64_t)(done+take)*width>0xc0000000ull) return fault(s,"nt-port-buffer");
        if(write && !rd(s,at,chunk,take*width)) return fault(s,"nt-port-buffer");
        for(uint32_t i=0;i<take;i++) {
            bool ok=false;uint32_t value=0;
            if(write) value=width==1?chunk[i]:width==2?pe_u16(chunk+i*2):pe_u32(chunk+i*4);
            uint32_t result=s->port?s->port(s->context,port,width,write,value,&ok):0;
            if(!ok) return fault(s,"nt-port-ownership");
            if(!write) { if(width==1) chunk[i]=(uint8_t)result;else if(width==2) pe_put16(chunk+i*2,(uint16_t)result);else pe_put32(chunk+i*4,result); }
        }
        if(!write && !wr(s,at,chunk,take*width)) return fault(s,"nt-port-buffer");
        done+=take;
    }
    return 0;
}
/* Bounded CRT string helpers (MSVC semantics). Strings are read through the
 * host; a string longer than CRT_BOUND units, or a search doing more than
 * CRT_WORK comparisons, is a contained fault rather than a kernel loop. */
#define CRT_BOUND_UNITS 65536u
#define CRT_WORK (32u*1024u*1024u)
static int crt_unit(struct ndis_nt_services *s,uint32_t at,uint32_t index,unsigned width,uint32_t *out)
{
    uint16_t c=0;
    if(index>=CRT_BOUND_UNITS || at>UINT32_MAX-index*width || !rd(s,at+index*width,&c,width)) return 0;
    *out=c;return 1;
}
static uint64_t crt_strrchr(struct ndis_nt_services *s,uint32_t text,uint32_t ch)
{
    uint32_t found=0;
    for(uint32_t i=0;;i++) {
        uint32_t c;if(!crt_unit(s,text,i,1,&c)) return fault(s,"nt-crt-bounds");
        if(c==(ch&255u)) found=text+i;
        if(!c) return found;
    }
}
static uint64_t crt_search(struct ndis_nt_services *s,uint32_t hay,uint32_t needle,unsigned width)
{
    uint32_t first;if(!crt_unit(s,needle,0,width,&first)) return fault(s,"nt-crt-bounds");
    if(!first) return hay;
    uint32_t work=0;
    for(uint32_t i=0;;i++) {
        uint32_t c;if(!crt_unit(s,hay,i,width,&c)) return fault(s,"nt-crt-bounds");
        if(!c) return 0;
        for(uint32_t j=0;;j++) {
            uint32_t x,y;
            if(++work>CRT_WORK || !crt_unit(s,needle,j,width,&y)) return fault(s,"nt-crt-bounds");
            if(!y) return hay+i*width;
            if(!crt_unit(s,hay,i+j,width,&x)) return fault(s,"nt-crt-bounds");
            if(x!=y) break;
        }
    }
}
static uint64_t crt_wcscpy(struct ndis_nt_services *s,uint32_t dest,uint32_t source)
{
    for(uint32_t i=0;;i++) {
        uint32_t c;uint16_t unit;
        if(!crt_unit(s,source,i,2,&c)) return fault(s,"nt-crt-bounds");
        unit=(uint16_t)c;
        if(dest>UINT32_MAX-2*i || !wr(s,dest+2*i,&unit,2)) return fault(s,"nt-crt-bounds");
        if(!c) return dest;
    }
}
static uint64_t crt_atoi(struct ndis_nt_services *s,uint32_t text)
{
    /* atol: leading white space, an optional sign, decimal digits; the
     * total wraps modulo 2^32 like MSVC's accumulation. */
    uint32_t i=0,c,total=0;bool negative=false;
    for(;;i++) { if(!crt_unit(s,text,i,1,&c)) return fault(s,"nt-crt-bounds");if(c!=' ' && (c<9 || c>13)) break; }
    if(c=='-' || c=='+') { negative=c=='-';if(!crt_unit(s,text,++i,1,&c)) return fault(s,"nt-crt-bounds"); }
    while(c>='0' && c<='9') { total=total*10+(c-'0');if(!crt_unit(s,text,++i,1,&c)) return fault(s,"nt-crt-bounds"); }
    return negative?0-total:total;
}
static uint64_t crt_strncat(struct ndis_nt_services *s,uint32_t dest,uint32_t source,uint32_t count)
{
    uint32_t end=0,c;
    for(;;end++) { if(!crt_unit(s,dest,end,1,&c)) return fault(s,"nt-crt-bounds");if(!c) break; }
    uint32_t i=0;
    for(;i<count;i++) {
        if(!crt_unit(s,source,i,1,&c)) return fault(s,"nt-crt-bounds");
        if(!c) break;
        uint8_t b=(uint8_t)c;if(end+i>=CRT_BOUND_UNITS || !wr(s,dest+end+i,&b,1)) return fault(s,"nt-crt-bounds");
    }
    uint8_t nul=0;return end+i<CRT_BOUND_UNITS && wr(s,dest+end+i,&nul,1)?dest:fault(s,"nt-crt-bounds");
}
static uint64_t crt_wcsupr(struct ndis_nt_services *s,uint32_t text)
{
    for(uint32_t i=0;;i++) {
        uint32_t c;if(!crt_unit(s,text,i,2,&c)) return fault(s,"nt-crt-bounds");
        if(!c) return text;
        uint16_t upper=ndis_nt_upcase((uint16_t)c);
        if(upper!=c && !wr(s,text+2*i,&upper,2)) return fault(s,"nt-crt-bounds");
    }
}
/* MSVC printf family as the NT kernel CRT exports it (sprintf, _snprintf,
 * _vsnprintf, DbgPrint): flags - + space # 0, width and precision with *,
 * size prefixes h l L ll I I32 I64 w, conversions d i u o x X c C s S Z p n
 * (%Z/%wZ: ANSI_STRING/UNICODE_STRING; NULL prints "(null)"; a wide
 * character the system code page cannot represent prints its default '?').
 * An unknown conversion character is copied, as the MSVC CRT does. The
 * floating-point conversions (e E f g G a A, round 20) are below crt_fill. */
/* fx-ndis round 20: cut, the bounded output (_snprintf/_vsnprintf past
 * count, DbgPrint past its line) is full: formatting stops there, since the
 * result no longer depends on the rest (-1, or the bounded line), instead of
 * counting a field of up to 2^31 characters in the kernel. */
struct crt_out {
    struct ndis_nt_services *s;
    uint32_t at,limit,count,written;bool bounded,failed,cut;
    char *text;uint32_t text_capacity;
    uint8_t buffer[64];unsigned fill;
};
static void crt_flush(struct crt_out *o)
{
    if(o->text || !o->fill || o->failed) { o->fill=0;return; }
    if(o->at>UINT32_MAX-o->written || !wr(o->s,o->at+o->written,o->buffer,o->fill)) o->failed=true;
    o->written+=o->fill;o->fill=0;
}
static void crt_emit(struct crt_out *o,uint8_t c)
{
    if(o->bounded && o->count>=o->limit) { o->count++;o->cut=true;return; }
    if(o->text) { if(o->count+1<o->text_capacity) o->text[o->count]=(char)c;else o->cut=true; }
    else { o->buffer[o->fill++]=c;if(o->fill==sizeof(o->buffer)) crt_flush(o); }
    o->count++;
}
static bool crt_stop(const struct crt_out *o) { return o->failed || o->cut; }
static void crt_pad(struct crt_out *o,uint8_t c,int32_t n) { while(n-->0 && !crt_stop(o)) crt_emit(o,c); }
struct crt_args { uint32_t at; };
static int crt_arg(struct crt_out *o,struct crt_args *ap,uint32_t *value)
{
    if(ap->at>UINT32_MAX-4 || !rd(o->s,ap->at,value,4)) return 0;
    ap->at+=4;return 1;
}
static int crt_char_of(uint32_t unit) { int b=ciuki_ansi_byte(ciuki_system_ansi_page(),unit);return b<0?'?':b; }
static int crt_string(struct crt_out *o,uint32_t at,bool wide,int32_t counted,int32_t precision,int32_t width,bool left)
{
    /* counted>=0: exactly that many units (a %Z string); else NUL-terminated. */
    static const char null_text[]="(null)";
    uint32_t length=0,c;
    bool null=!at;
    if(null) length=6;
    else for(;(precision<0 || length<(uint32_t)precision) && (counted<0 || length<(uint32_t)counted);length++) {
        if(!crt_unit(o->s,at,length,wide?2:1,&c)) return 0;
        if(counted<0 && !c) break;
    }
    if(null && precision>=0 && (uint32_t)precision<length) length=(uint32_t)precision;
    if(!left) crt_pad(o,' ',width-(int32_t)length);
    for(uint32_t i=0;i<length && !crt_stop(o);i++) {
        if(null) { crt_emit(o,(uint8_t)null_text[i]);continue; }
        if(!crt_unit(o->s,at,i,wide?2:1,&c)) return 0;
        crt_emit(o,(uint8_t)(wide?crt_char_of(c):(int)c));
    }
    if(left) crt_pad(o,' ',width-(int32_t)length);
    return 1;
}
#define CRT_LEFT 1u
#define CRT_PLUS 2u
#define CRT_SPACE 4u
#define CRT_ALT 8u
#define CRT_ZERO 16u
static void crt_number(struct crt_out *o,uint64_t value,bool negative,unsigned base,bool upper,unsigned flags,int32_t width,int32_t precision)
{
    char digits[24];unsigned n=0;
    const char *set=upper?"0123456789ABCDEF":"0123456789abcdef";
    while(value) {
        uint64_t rem;
        if(value>>32) value=udivmod(value,base,&rem);
        else { rem=(uint32_t)value%base;value=(uint32_t)value/base; }
        digits[n++]=set[rem];
    }
    char prefix[3];unsigned p=0;
    if(negative) prefix[p++]='-';else if(flags&CRT_PLUS) prefix[p++]='+';else if(flags&CRT_SPACE) prefix[p++]=' ';
    if((flags&CRT_ALT) && base==16 && n) { prefix[p++]='0';prefix[p++]=upper?'X':'x'; }
    int32_t zeros=precision>(int32_t)n?precision-(int32_t)n:0;
    if((flags&CRT_ALT) && base==8 && !zeros && (!n || digits[n-1]!='0')) zeros=1;
    if(precision<0 && !n) zeros=1; /* default precision 1: a zero value prints "0" */
    int32_t body=(int32_t)(p+n)+zeros;
    if(!(flags&CRT_LEFT) && (!(flags&CRT_ZERO) || precision>=0)) crt_pad(o,' ',width-body);
    for(unsigned i=0;i<p;i++) crt_emit(o,(uint8_t)prefix[i]);
    if(!(flags&CRT_LEFT) && (flags&CRT_ZERO) && precision<0) crt_pad(o,'0',width-body);
    crt_pad(o,'0',zeros);
    while(n) crt_emit(o,(uint8_t)digits[--n]);
    if(flags&CRT_LEFT) crt_pad(o,' ',width-body);
}
/* fx-ndis round 20 (lead decision 1): the floating-point conversions e E f g
 * G a A, as the NT kernel CRT formats them. ReactOS 0.4.15
 * sdk/lib/crt/printf/streamout.c format_float is the NT CRT port the lead
 * named, but it stops at 17 digits and leaves %a as a FIXME; the digits,
 * rounding and the special values therefore follow the legacy msvcrt mode of
 * Wine 10.0 dlls/msvcrt/printf.h (pf_output_fp, pf_output_hex_fp,
 * pf_output_special_fp with legacy_msvcrt_compat and three_digit_exp, as
 * its conformance tests check against native msvcrt): exact decimal digits
 * rounded half up, a three-digit exponent, "1.#INF", "-1.#IND", "1.#QNAN"
 * rounded as text ("%.2f" of infinity prints "1.#J"), with native msvcrt's
 * 17 significant digits (crt_float). Microsoft documents
 * these pre-2015 forms in "Format specification syntax: printf and wprintf
 * functions" (infinity and NaN formatting). The conversion is integer-only:
 * the kernel is built with -mno-80387, so the driver's x87/FPU state, which
 * KeSaveFloatingPointState exists to preserve, is never touched; the double
 * is read as its 64-bit pattern from the driver's argument list (MSVC long
 * double is the same 8-byte double). */
#define CRT_FLOAT_DIGITS 772u /* 2^-1074 has 751 significant digits; 2^1024 has 309 */
#define CRT_FLOAT_LIMBS 200u  /* base 10^4 */
struct crt_float { char d[CRT_FLOAT_DIGITS]; uint32_t n; int32_t radix; }; /* 0.d x 10^radix */
static void crt_big_mul(uint16_t *limb,uint32_t *count,uint32_t factor)
{
    uint32_t carry=0;
    for(uint32_t i=0;i<*count;i++) { uint32_t v=(uint32_t)limb[i]*factor+carry;limb[i]=(uint16_t)(v%10000u);carry=v/10000u; }
    while(carry && *count<CRT_FLOAT_LIMBS) { limb[(*count)++]=(uint16_t)(carry%10000u);carry/=10000u; }
}
static void crt_big_add(uint16_t *limb,uint32_t *count,uint32_t value)
{
    for(uint32_t i=0;value && i<CRT_FLOAT_LIMBS;i++) {
        if(i==*count) { limb[i]=0;(*count)++; }
        uint32_t v=limb[i]+value%10000u;value/=10000u;
        limb[i]=(uint16_t)(v%10000u);value+=v/10000u;
    }
}
/* The exact decimal expansion of a finite magnitude (sign bit ignored). */
static void crt_decimal(uint64_t bits,struct crt_float *f)
{
    uint32_t biased=(uint32_t)(bits>>52)&0x7ffu;uint64_t m=bits&((1ull<<52)-1);
    int32_t e2;
    if(biased) { m|=1ull<<52;e2=(int32_t)biased-1075; } else e2=-1074;
    if(!m) { f->d[0]='0';f->n=1;f->radix=1;return; }
    while(!(m&1)) { m>>=1;e2++; }
    uint16_t limb[CRT_FLOAT_LIMBS];uint32_t count=0;
    crt_big_add(limb,&count,(uint32_t)(m>>32));
    crt_big_mul(limb,&count,65536u);crt_big_mul(limb,&count,65536u);
    crt_big_add(limb,&count,(uint32_t)m);
    int32_t shift=0;
    if(e2>0) for(int32_t k=e2;k>0;k-=16) crt_big_mul(limb,&count,1u<<(k>16?16:k));
    else for(int32_t k=-e2;k>0;k-=6) { static const uint16_t five[7]={1,5,25,125,625,3125,15625};
                                        crt_big_mul(limb,&count,five[k>6?6:k]); }
    if(e2<0) shift=-e2; /* m x 2^e2 = (m x 5^-e2) x 10^e2 */
    uint32_t n=0;char top[4];unsigned t=0;
    for(uint32_t v=limb[count-1];v;v/=10) top[t++]=(char)('0'+v%10);
    while(t && n<CRT_FLOAT_DIGITS) f->d[n++]=top[--t];
    for(uint32_t i=count-1;i-- && n+4<=CRT_FLOAT_DIGITS;) {
        uint32_t v=limb[i];
        f->d[n+3]=(char)('0'+v%10);v/=10;f->d[n+2]=(char)('0'+v%10);v/=10;
        f->d[n+1]=(char)('0'+v%10);f->d[n]=(char)('0'+v/10);n+=4;
    }
    f->radix=(int32_t)n-shift;
    while(n>1 && f->d[n-1]=='0') n--;
    f->n=n;
}
static char crt_digit(const struct crt_float *f,int64_t i) { return i>=0 && i<(int64_t)f->n?f->d[i]:'0'; }
/* Keep `keep` significant digits, rounding half up (legacy msvcrt). */
static void crt_round(struct crt_float *f,int64_t keep)
{
    if(keep>=(int64_t)f->n) return;
    if(keep<=0) {
        bool up=keep==0 && f->d[0]>='5';
        f->d[0]=up?'1':'0';f->n=1;if(up) f->radix++;
        return;
    }
    bool up=f->d[keep]>='5';f->n=(uint32_t)keep;
    for(int64_t i=keep-1;up && i>=0;i--) { if(f->d[i]=='9') f->d[i]='0';else { f->d[i]++;up=false; } }
    if(up) { f->d[0]='1';f->radix++; } /* every kept digit was 9: the rest are now 0 */
}
/* Wine pf_fill: sign, then zero padding, or spaces before the sign; left
 * alignment pads with spaces after the body. */
static void crt_fill(struct crt_out *o,int64_t len,char sign,unsigned flags,int64_t field,bool before)
{
    if(before && sign && (flags&CRT_ZERO)) crt_emit(o,(uint8_t)sign);
    if(before!=!!(flags&CRT_LEFT)) for(int64_t i=len;i<field && !crt_stop(o);i++) crt_emit(o,before && (flags&CRT_ZERO)?'0':' ');
    if(before && sign && !(flags&CRT_ZERO)) crt_emit(o,(uint8_t)sign);
}
static void crt_text(struct crt_out *o,const char *text,int64_t precision,char sign,unsigned flags,int64_t width)
{
    int64_t len=(int64_t)strlen(text),field=width-(sign?1:0);
    if(precision>=0 && precision<len) len=precision;
    crt_fill(o,len,sign,flags,field,true);
    for(int64_t i=0;i<len;i++) crt_emit(o,(uint8_t)text[i]);
    crt_fill(o,len,sign,flags,field,false);
}
/* Prefix text, then the suffix zero-padded to suffix_field. Wine pads the
 * pair separately and keeps left alignment on the suffix, which would put
 * spaces inside the number ("-1.#INF  "); native msvcrt builds the whole
 * text first ("-1.#INF00"), so a left-aligned field is padded after the
 * suffix here. */
static void crt_pair(struct crt_out *o,const char *pfx,int64_t precision,char sign,unsigned flags,int64_t width,
                     const char *sfx,int64_t sfx_field,int64_t whole,uint32_t start)
{
    if(!(flags&CRT_LEFT)) {
        crt_text(o,pfx,precision,sign,flags,width);
        crt_text(o,sfx,-1,0,CRT_ZERO,sfx_field);
        return;
    }
    crt_text(o,pfx,precision,sign,flags&~(CRT_LEFT|CRT_ZERO),0);
    crt_text(o,sfx,-1,0,CRT_ZERO,sfx_field);
    for(int64_t done=(int64_t)(o->count-start);done<whole && !crt_stop(o);done++) crt_emit(o,' ');
}
/* Wine pf_output_special_fp, legacy branch. */
static void crt_special(struct crt_out *o,uint8_t c,bool negative,bool infinite,char sign,unsigned flags,int64_t width,int64_t precision)
{
    char pfx[16],sfx[8];unsigned p=0,q=0;
    bool hex=c=='a' || c=='A',general=c=='g' || c=='G';
    uint32_t start=o->count;int64_t whole=width;
    if(general) precision--;
    if(hex && (flags&CRT_ZERO)) {
        if(sign) { crt_emit(o,(uint8_t)sign);width--; }
        crt_emit(o,'0');crt_emit(o,c=='a'?'x':'X');width-=2;sign=0;
    } else if(hex) { pfx[p++]='0';pfx[p++]=c=='a'?'x':'X'; }
    pfx[p++]='1';pfx[p++]='.';pfx[p++]='#';
    const char *word=infinite?"INF":negative?"IND":"QNAN";
    for(const char *w=word;*w;w++) pfx[p++]=*w;
    pfx[p]=0;
    int64_t frac=1+(int64_t)strlen(word),pfx_len=p;
    if(precision>=0 && precision<frac) pfx[pfx_len+precision-frac-1]++;
    if(hex || c=='e' || c=='E') {
        sfx[q++]=c=='a'?'p':c=='A'?'P':(char)c;sfx[q++]='+';sfx[q++]='0';
        if(c=='e' || c=='E') { sfx[q++]='0';sfx[q++]='0'; }
    }
    sfx[q]=0;
    int64_t sfx_len=!(flags&CRT_ALT) && general?frac:precision;
    if(sfx_len==-1) sfx_len=hex?13:general?-1:6;
    sfx_len+=(int64_t)q-frac;
    if(sfx_len>0) width-=sfx_len;
    if(precision>=0) { if(!precision) precision--;precision+=pfx_len-frac; }
    crt_pair(o,pfx,precision,sign,flags,width,sfx,sfx_len,whole,start);
}
/* Wine pf_output_hex_fp with legacy rounding (a digit of 8 or more rounds up). */
static void crt_hex_float(struct crt_out *o,uint8_t c,uint64_t bits,char sign,unsigned flags,int64_t width,int64_t precision)
{
    const char *set=c=='A'?"0123456789ABCDEF":"0123456789abcdef";
    char pfx[24],sfx[8];unsigned p=0,q=0;int64_t sfx_len=0,whole=width;uint32_t start=o->count;
    int32_t exp=(int32_t)((bits>>52)&0x7ffu)-1023;uint64_t mant=bits&((1ull<<52)-1);
    if(flags&CRT_ZERO) {
        if(sign) { crt_emit(o,(uint8_t)sign);width--; }
        crt_emit(o,'0');crt_emit(o,c=='a'?'x':'X');width-=2;sign=0;
    } else { pfx[p++]='0';pfx[p++]=c=='a'?'x':'X'; }
    unsigned lead=p;
    if(exp==-1023) { if(!mant) exp=0;else exp++;pfx[p++]='0'; } else pfx[p++]='1';
    pfx[p++]='.';
    char *digits=pfx+p;
    for(int r=12;r>=0;r--) { digits[r]=set[mant&15];mant>>=4; }
    if(!precision) {
        if(digits[0]>='8') pfx[lead]++;
        if(!(flags&CRT_ALT)) p--; /* drop the point */
    } else if(precision>0 && precision<13) {
        bool up=digits[precision]>='8';
        for(int64_t r=precision-1;r>=0 && up;r--) {
            up=false;
            if(digits[r]=='f' || digits[r]=='F') { digits[r]='0';up=true; }
            else if(digits[r]=='9') digits[r]=c=='a'?'a':'A';
            else digits[r]++;
        }
        if(up) pfx[lead]++;
        p+=(unsigned)precision;
    } else {
        p+=13;
        if(precision>13) sfx_len+=precision-13;
    }
    pfx[p]=0;
    sfx[q++]=c=='a'?'p':'P';
    uint32_t magnitude=exp<0?(uint32_t)-exp:(uint32_t)exp;sfx[q++]=exp<0?'-':'+';
    char rev[6];unsigned r=0;do { rev[r++]=(char)('0'+magnitude%10);magnitude/=10; } while(magnitude);
    while(r) sfx[q++]=rev[--r];
    sfx[q]=0;sfx_len+=q;
    width-=sfx_len;
    crt_pair(o,pfx,-1,sign,flags,width,sfx,sfx_len,whole,start);
}
/* Wine pf_output_fp (legacy msvcrt: half-up rounding, three-digit exponent). */
static void crt_float(struct crt_out *o,uint8_t c,uint64_t bits,unsigned flags,int32_t width,int32_t precision)
{
    bool negative=!!(bits>>63);bits&=~(1ull<<63);
    char sign=negative?'-':(flags&CRT_PLUS)?'+':(flags&CRT_SPACE)?' ':0;
    if(((bits>>52)&0x7ffu)==0x7ffu) { crt_special(o,c,negative,!(bits&((1ull<<52)-1)),sign,flags,width,precision);return; }
    if(c=='a' || c=='A') { crt_hex_float(o,c,bits,sign,flags,width,precision);return; }
    /* The MSVC CRT converts through 17 significant digits ($I10_OUTPUT via
     * _fltout2) and rounds the requested precision from that string: native
     * msvcrt prints "%.30f" of 1/3 as 0.333333333333333310000000000000
     * (Wine 10.0 dlls/msvcrt/tests/printf.c, the native expectation of a
     * TODO case). */
    struct crt_float f;crt_decimal(bits,&f);crt_round(&f,17);
    int64_t p=precision<0?6:precision;
    bool fixed=c=='f',general=c=='g' || c=='G',trim=false;
    uint8_t letter=c=='E' || c=='G'?'E':'e';
    int64_t round_pos=p;
    if(fixed) round_pos+=f.radix;
    else if(!p || !general) round_pos++;
    crt_round(&f,round_pos);
    if(general) {
        trim=true;
        if(f.radix>=-3 && f.radix<=p) { fixed=true;p=(p?p:1)-f.radix; }
        else if(p>0) p--;
    }
    if(trim && !(flags&CRT_ALT))
        while(p>0 && crt_digit(&f,fixed?f.radix+p-1:p)=='0') p--;
    int32_t x=f.radix-1;
    bool exponent=!fixed && (!trim || x);
    int64_t len=p+(p || (flags&CRT_ALT)?1:0);
    if(fixed) len+=f.radix>0?f.radix:1;
    else len+=exponent?6:1;
    int64_t field=(int64_t)width-(sign?1:0);
    crt_fill(o,len,sign,flags,field,true);
    if(fixed) {
        if(f.radix<=0) crt_emit(o,'0');
        for(int64_t i=0;i<f.radix && !crt_stop(o);i++) crt_emit(o,(uint8_t)crt_digit(&f,i));
        if(p || (flags&CRT_ALT)) crt_emit(o,'.');
        for(int64_t k=0;k<p && !crt_stop(o);k++) crt_emit(o,(uint8_t)crt_digit(&f,f.radix+k));
    } else {
        crt_emit(o,(uint8_t)crt_digit(&f,0));
        if(p || (flags&CRT_ALT)) crt_emit(o,'.');
        for(int64_t k=1;k<=p && !crt_stop(o);k++) crt_emit(o,(uint8_t)crt_digit(&f,k));
        if(exponent) {
            uint32_t magnitude=x<0?(uint32_t)-x:(uint32_t)x;
            crt_emit(o,letter);crt_emit(o,x<0?'-':'+');
            crt_emit(o,(uint8_t)('0'+magnitude/100));crt_emit(o,(uint8_t)('0'+magnitude/10%10));crt_emit(o,(uint8_t)('0'+magnitude%10));
        }
    }
    crt_fill(o,len,sign,flags,field,false);
}
static int crt_format(struct crt_out *o,uint32_t format,struct crt_args *ap)
{
    for(uint32_t i=0;;) {
        uint32_t c;if(!crt_unit(o->s,format,i++,1,&c)) return 0;
        if(!c) return 1;
        if(o->failed) return 0;
        if(o->cut) return 1;
        if(c!='%') { crt_emit(o,(uint8_t)c);continue; }
        unsigned flags=0;int32_t width=0,precision=-1;
        for(;;) {
            if(!crt_unit(o->s,format,i,1,&c)) return 0;
            unsigned f=c=='-'?CRT_LEFT:c=='+'?CRT_PLUS:c==' '?CRT_SPACE:c=='#'?CRT_ALT:c=='0'?CRT_ZERO:0;
            if(!f) break;
            flags|=f;i++;
        }
        if(c=='*') {
            uint32_t v;if(!crt_arg(o,ap,&v)) return 0;
            width=(int32_t)v;if(width<0) { flags|=CRT_LEFT;width=width==INT32_MIN?INT32_MAX:-width; }
            i++;if(!crt_unit(o->s,format,i,1,&c)) return 0;
        } else while(c>='0' && c<='9') {
            width=width>(INT32_MAX-9)/10?INT32_MAX:width*10+(int32_t)(c-'0');
            i++;if(!crt_unit(o->s,format,i,1,&c)) return 0;
        }
        if(c=='.') {
            precision=0;i++;if(!crt_unit(o->s,format,i,1,&c)) return 0;
            if(c=='*') {
                uint32_t v;if(!crt_arg(o,ap,&v)) return 0;
                precision=(int32_t)v<0?-1:(int32_t)v;
                i++;if(!crt_unit(o->s,format,i,1,&c)) return 0;
            } else while(c>='0' && c<='9') {
                precision=precision>(INT32_MAX-9)/10?INT32_MAX:precision*10+(int32_t)(c-'0');
                i++;if(!crt_unit(o->s,format,i,1,&c)) return 0;
            }
        }
        bool wide64=false,half=false,longer=false;
        for(;;) {
            uint32_t d=0,e=0;
            if(c=='h') { half=true;i++; }
            else if(c=='l' || c=='w') {
                if(c=='l' && crt_unit(o->s,format,i+1,1,&d) && d=='l') { wide64=true;i+=2; }
                else { longer=true;i++; }
            } else if(c=='L') { longer=true;i++; }
            else if(c=='I') {
                if(crt_unit(o->s,format,i+1,1,&d) && crt_unit(o->s,format,i+2,1,&e) && d=='6' && e=='4') { wide64=true;i+=3; }
                else if(d=='3' && e=='2') i+=3;
                else i++; /* I: pointer sized, 32 bits on x86 */
            } else break;
            if(!crt_unit(o->s,format,i,1,&c)) return 0;
        }
        i++;
        switch(c) {
        case 'd':case 'i':case 'u':case 'o':case 'x':case 'X': {
            uint32_t low,high=0;
            if(!crt_arg(o,ap,&low) || (wide64 && !crt_arg(o,ap,&high))) return 0;
            uint64_t v=(uint64_t)high<<32|low;bool negative=false;
            if(!wide64 && half) v=(c=='d' || c=='i')?(uint64_t)(int64_t)(int16_t)low:(uint16_t)low;
            else if(!wide64 && (c=='d' || c=='i')) v=(uint64_t)(int64_t)(int32_t)low;
            if((c=='d' || c=='i') && (int64_t)v<0) { negative=true;v=0-v; }
            unsigned base=c=='o'?8:(c=='x' || c=='X')?16:10;
            if(base!=10) flags&=~(CRT_PLUS|CRT_SPACE);
            crt_number(o,v,negative,base,c=='X',flags,width,precision);
            break;
        }
        case 'p': {
            uint32_t v;if(!crt_arg(o,ap,&v)) return 0;
            crt_number(o,v,false,16,true,flags&CRT_LEFT,width,8);
            break;
        }
        case 'c':case 'C': {
            uint32_t v;if(!crt_arg(o,ap,&v)) return 0;
            bool wide=c=='C'?!half:longer;
            if(!(flags&CRT_LEFT)) crt_pad(o,' ',width-1);
            crt_emit(o,(uint8_t)(wide?crt_char_of(v&0xffffu):(int)(v&255u)));
            if(flags&CRT_LEFT) crt_pad(o,' ',width-1);
            break;
        }
        case 's':case 'S': {
            uint32_t v;if(!crt_arg(o,ap,&v)) return 0;
            bool wide=c=='S'?!half:longer;
            if(!crt_string(o,v,wide,-1,precision,width,(flags&CRT_LEFT)!=0)) return 0;
            break;
        }
        case 'Z': {
            uint32_t v;struct ndis_nt_string str={0,0,0};if(!crt_arg(o,ap,&v) || (v && !rd(o->s,v,&str,8))) return 0;
            int32_t units=longer?str.length/2:str.length;
            if(!crt_string(o,v?str.buffer:0,longer,units,precision,width,(flags&CRT_LEFT)!=0)) return 0;
            break;
        }
        case 'n': {
            uint32_t v;if(!crt_arg(o,ap,&v)) return 0;
            uint32_t count=o->count;
            if(!wr(o->s,v,&count,half?2:4)) return 0;
            break;
        }
        case 'e':case 'E':case 'f':case 'g':case 'G':case 'a':case 'A': {
            uint32_t low,high;if(!crt_arg(o,ap,&low) || !crt_arg(o,ap,&high)) return 0;
            crt_float(o,(uint8_t)c,(uint64_t)high<<32|low,flags,width,precision);
            break;
        }
        default:crt_emit(o,(uint8_t)c);break;
        }
    }
}
/* sprintf(buffer, format, ...): the whole output and a NUL. _snprintf and
 * _vsnprintf(buffer, count, format, ...|va_list): at most count characters;
 * a NUL only when the output is shorter than count; -1 when it was cut. */
static uint64_t crt_printf(struct ndis_nt_services *s,uint32_t buffer,bool bounded,uint32_t count,uint32_t format,uint32_t args)
{
    struct crt_out o={.s=s,.at=buffer,.limit=count,.bounded=bounded};struct crt_args ap={args};
    if(!crt_format(&o,format,&ap)) return ndis_host_live(s->runtime->host)?fault(s,"nt-printf-arguments"):NDIS_NT_CANCELLED;
    uint32_t total=o.count;
    if(!bounded || total<count) crt_emit(&o,0);
    crt_flush(&o);
    if(o.failed) return fault(s,"nt-printf-output");
    return bounded && total>count?UINT32_MAX:total;
}
/* DbgPrint: the formatted text in the kernel log (one bounded line per call,
 * at most NDIS_NT_DEBUG_LINES per host lifetime); STATUS_SUCCESS. */
static uint64_t debug_print(struct ndis_nt_services *s,uint32_t format,uint32_t args)
{
    char text[NDIS_NT_DEBUG_TEXT];
    struct crt_out o={.s=s,.text=text,.text_capacity=sizeof(text)};struct crt_args ap={args};
    if(!crt_format(&o,format,&ap)) return ndis_host_live(s->runtime->host)?fault(s,"nt-dbgprint-arguments"):NDIS_NT_CANCELLED;
    uint32_t n=o.count<sizeof(text)-1?o.count:(uint32_t)sizeof(text)-1;
    while(n && (text[n-1]=='\n' || text[n-1]=='\r')) n--;
    for(uint32_t i=0;i<n;i++) if((uint8_t)text[i]<32 || (uint8_t)text[i]==127) text[i]=' ';
    text[n]=0;
    if(s->debug && s->debug_lines<NDIS_NT_DEBUG_LINES) { s->debug_lines++;s->debug(s->context,text); }
    return 0;
}
/* RtlUnicodeStringToInteger (ReactOS sdk/lib/rtl/unicode.c). */
static uint64_t unicode_to_integer(struct ndis_nt_services *s,uint32_t string,uint32_t base,uint32_t out)
{
    struct ndis_nt_string str;
    if(!rd(s,string,&str,8)) return fault(s,"nt-unicode-integer");
    uint32_t n=str.length/2,i=0,c=0,total=0;bool minus=false;
#define UNIT(k) (crt_unit(s,str.buffer,(k),2,&c)?1:(fault(s,"nt-unicode-integer"),0))
    while(i<n) { if(!UNIT(i)) return NDIS_NT_INVALID;if(c>' ') break;i++; }
    if(i<n) { if(!UNIT(i)) return NDIS_NT_INVALID;if(c=='+') i++;else if(c=='-') { minus=true;i++; } }
    if(!base) {
        base=10;
        uint32_t c0=0,c1=0;
        if(n-i>=2 && UNIT(i)) { c0=c;if(UNIT(i+1)) c1=c; }
        if(!ndis_host_live(s->runtime->host)) return NDIS_NT_CANCELLED;
        if(n-i>=2 && c0=='0' && (c1=='b' || c1=='o' || c1=='x')) { base=c1=='b'?2:c1=='o'?8:16;i+=2; }
    } else if(base!=2 && base!=8 && base!=10 && base!=16) return 0xc000000du;
    if(!out) return 0xc0000005u;
    for(;i<n;i++) {
        if(!UNIT(i)) return NDIS_NT_INVALID;
        uint32_t digit=c>='0' && c<='9'?c-'0':c>='A' && c<='Z'?c-'A'+10:c>='a' && c<='z'?c-'a'+10:99;
        if(digit>=base) break;
        total=total*base+digit;
    }
#undef UNIT
    total=minus?0-total:total;
    return wr(s,out,&total,4)?0:fault(s,"nt-unicode-integer");
}
/* ---- fx-ndis round 20: the WDM IRP path ----------------------------
 * ReactOS 0.4.15 ntoskrnl/io/iomgr/irp.c (IoAllocateIrp,
 * IoBuildAsynchronous/SynchronousFsdRequest, IofCallDriver,
 * IofCompleteRequest) and drivers/bus/pci/pdo.c (PdoPnpControl,
 * PdoQueryInterface, PdoReadConfig, PdoWriteConfig). x86 layouts: IRP
 * 0x70 bytes (IoStatus +0x18, StackCount +0x22, CurrentLocation +0x23,
 * UserIosb +0x28, UserEvent +0x2c, UserBuffer +0x3c, CurrentStackLocation
 * +0x60), IO_STACK_LOCATION 0x24 (Major +0, Minor +1, Control +3,
 * Parameters +4, DeviceObject +0x14, CompletionRoutine +0x1c, Context
 * +0x20). The pack's miniports (Broadcom bcmwl5.sys: a PCMCIA_INTERFACE_
 * STANDARD query on 16-bit PC Card adapters; NVIDIA nvefd*.sys: a private
 * interface) send IRP_MJ_PNP to the next device object NdisMGetDeviceProperty
 * returned, which is the PCI PDO. */
void ndis_nt_device_object(uint8_t out[NDIS_NT_DEVICE_OBJECT],uint8_t stack_size,uint32_t type,uint32_t flags,uint32_t attached)
{
    memset(out,0,NDIS_NT_DEVICE_OBJECT);
    pe_put16(out,3);pe_put16(out+2,NDIS_NT_DEVICE_OBJECT);   /* IO_TYPE_DEVICE, Size */
    pe_put32(out+0x10,attached);pe_put32(out+0x1c,flags);pe_put32(out+0x2c,type);
    out[0x30]=stack_size;
}
static int nt_error(uint32_t status) { return (status>>30)==3; }
static int built_index(struct ndis_nt_services *s,uint32_t irp)
{ for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->built[i].live && s->built[i].address==irp) return (int)i;return -1; }
/* IoBuildSynchronousFsdRequest(Major, DeviceObject, Buffer, Length,
 * StartingOffset, Event, IoStatusBlock): an IRP of DeviceObject->StackSize
 * locations, the next one carrying the major function; READ/WRITE to a
 * device without DO_BUFFERED_IO/DO_DIRECT_IO pass the buffer as UserBuffer
 * with Length and ByteOffset. NULL when no IRP can be allocated. */
static uint64_t io_build_synchronous(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    uint8_t device[NDIS_NT_DEVICE_OBJECT];
    if(r->host->irql>1 || !rd(s,a[1],device,NDIS_NT_DEVICE_OBJECT) || pe_u16(device)!=3) return fault(s,"nt-irp-build-device");
    uint8_t stacks=device[0x30];
    if(!stacks || stacks>8 || (a[0]&0xffu)!=a[0] || a[0]>0x1b) return fault(s,"nt-irp-build-arguments");
    unsigned slot=0;while(slot<NDIS_NT_OBJECTS && s->built[slot].live) slot++;
    uint32_t bytes=NDIS_NT_IRP+stacks*NDIS_NT_STACK_LOCATION;
    uint32_t irp=slot<NDIS_NT_OBJECTS?ndis_nt_pool(r,0,bytes,0x20707249):0; /* 'Irp ' */
    if(!irp) return 0;
    uint8_t head[NDIS_NT_IRP]={0},next[NDIS_NT_STACK_LOCATION]={0};
    pe_put16(head,6);pe_put16(head+2,(uint16_t)bytes);head[0x22]=stacks;head[0x23]=(uint8_t)(stacks+1);
    pe_put32(head+0x28,a[6]);pe_put32(head+0x2c,a[5]);
    pe_put32(head+0x60,irp+NDIS_NT_IRP+stacks*NDIS_NT_STACK_LOCATION); /* one past the last location */
    next[0]=(uint8_t)a[0];
    if(a[0]==3 || a[0]==4) {                                             /* IRP_MJ_READ, IRP_MJ_WRITE */
        uint32_t offset[2]={0,0};
        if(a[4] && !rd(s,a[4],offset,8)) return fault(s,"nt-irp-build-offset");
        pe_put32(head+0x3c,a[2]);pe_put32(next+4,a[3]);pe_put32(next+0xc,offset[0]);pe_put32(next+0x10,offset[1]);
    }
    uint8_t zero[NDIS_NT_STACK_LOCATION]={0};
    if(!wr(s,irp,head,NDIS_NT_IRP)) return fault(s,"nt-irp-build-write");
    for(unsigned i=0;i+1<stacks;i++) if(!wr(s,irp+NDIS_NT_IRP+i*NDIS_NT_STACK_LOCATION,zero,sizeof(zero))) return fault(s,"nt-irp-build-write");
    if(!wr(s,irp+NDIS_NT_IRP+(stacks-1u)*NDIS_NT_STACK_LOCATION,next,sizeof(next))) return fault(s,"nt-irp-build-write");
    s->built[slot].address=irp;s->built[slot].event=a[5];s->built[slot].iosb=a[6];s->built[slot].live=true;
    return irp;
}
/* The PCI PDO's IRP_MJ_PNP dispatch (ReactOS PdoPnpControl): the status
 * starts as the IRP's; READ_CONFIG/WRITE_CONFIG move PCI configuration
 * bytes (PCI_WHICHSPACE_CONFIG only; a partial transfer is
 * STATUS_UNSUCCESSFUL with Information 0); QUERY_INTERFACE knows
 * GUID_BUS_INTERFACE_STANDARD and GUID_PCI_DEVICE_PRESENT_INTERFACE, whose
 * function tables CiukiOS does not provide yet, so every interface is
 * STATUS_NOT_SUPPORTED (the answer a PCI PDO gives for
 * GUID_PCMCIA_INTERFACE_STANDARD and any other); other minor functions keep
 * the status the sender set (STATUS_NOT_SUPPORTED by the WDM rule).
 * Other major functions: STATUS_INVALID_DEVICE_REQUEST. */
static uint32_t pdo_dispatch(struct ndis_nt_services *s,const uint8_t *stack,uint32_t *status,uint32_t *information)
{
    if(stack[0]!=0x1b) { *status=0xc0000010u;return 1; }
    const uint32_t which=pe_u32(stack+4),buffer=pe_u32(stack+8),offset=pe_u32(stack+0xc),length=pe_u32(stack+0x10);
    switch(stack[1]) {
    case 0x0f:case 0x10: {                                               /* IRP_MN_READ_CONFIG, WRITE_CONFIG */
        bool write=stack[1]==0x10;uint8_t data[256];unsigned done=0;
        if(which==0 && s->pci && offset<256 && length<=256-offset) {
            if(write && length && !rd(s,buffer,data,length)) return 0;
            done=s->pci(s->context,write,offset,data,length);
            if(!write && done && done<=length && !wr(s,buffer,data,done)) return 0;
        }
        if(done!=length || !length) { *status=0xc0000001u;*information=0; }
        else { *status=0;*information=length; }
        return 1;
    }
    case 0x08: {                                                         /* IRP_MN_QUERY_INTERFACE */
        uint8_t guid[16];                                                /* InterfaceType */
        if(!rd(s,which,guid,16)) return 0;
        *status=0xc00000bbu;return 1;
    }
    default:return 1;
    }
}
/* ---- fx-ndis round 22: IofCompleteRequest's walk with the driver's
 * completion routines (ReactOS 0.4.15 ntoskrnl/io/iomgr/irp.c
 * IofCompleteRequest, IopClearStackLocation; SL_* from xdk/iotypes.h).
 * Starting at the completing driver's location, each location in turn:
 * CurrentLocation/CurrentStackLocation advance past it, PendingReturned
 * takes its SL_PENDING_RETURNED, a new error status is recorded in it and in
 * the first location (SL_ERROR_RETURNED, Argument4); when its control asks
 * for this outcome (SL_INVOKE_ON_SUCCESS/ERROR, SL_INVOKE_ON_CANCEL with
 * Irp->Cancel) the location is cleared and its CompletionRoutine is called
 * with the device object of the location above (NULL at the top), the IRP
 * and its Context; STATUS_MORE_PROCESSING_REQUIRED ends the walk and leaves
 * the IRP to the routine's driver. Otherwise IoMarkIrpPending propagates and
 * the location is cleared. A completed walk leaves CurrentLocation at
 * StackCount+2 (a second completion is MULTIPLE_IRP_COMPLETE_REQUESTS) and
 * finishes the IRP as the I/O manager does for the IRPs this host builds. */
#define NT_MORE_PROCESSING 0xc0000016u
static void clear_location(uint8_t *stack)
{ stack[1]=0;stack[2]=0;stack[3]&=2u;memset(stack+4,0,12);memset(stack+0x18,0,4); }
static int completing_index(struct ndis_nt_services *s,uint32_t irp)
{ for(unsigned i=0;i<NDIS_NT_COMPLETING;i++) if(s->completing[i].live && s->completing[i].irp==irp) return (int)i;return -1; }
/* The I/O manager's part once the walk reaches the top (IopCompleteRequest
 * for IoBuildSynchronousFsdRequest/IoBuildDeviceIoControlRequest IRPs):
 * METHOD_BUFFERED output copied back (Information bytes, not on an error
 * status), the system buffer and output MDL released, UserIosb written,
 * UserEvent set, the IRP freed. An IoAllocateIrp IRP stays the driver's
 * (IoFreeIrp). 0 after a contained fault. */
static int irp_finish(struct ndis_nt_services *s,int b,uint32_t irp)
{
    struct ndis_nt_runtime *r=s->runtime;
    uint8_t head[NDIS_NT_IRP];
    if(!rd(s,irp,head,NDIS_NT_IRP)) return 0;
    uint32_t iosb[2]={pe_u32(head+0x18),pe_u32(head+0x1c)};
    if(s->built[b].system) {
        uint8_t chunk[256];uint32_t copy=iosb[1]<s->built[b].system_bytes?iosb[1]:s->built[b].system_bytes;
        uint32_t user=pe_u32(head+0x3c);
        if(s->built[b].input && !nt_error(iosb[0])) for(uint32_t at=0;at<copy;) {
            uint32_t n=copy-at>sizeof(chunk)?(uint32_t)sizeof(chunk):copy-at;
            if(!rd(s,s->built[b].system+at,chunk,n) || !wr(s,user+at,chunk,n)) return 0;
            at+=n;
        }
        if(!ndis_nt_free(r,s->built[b].system)) return 0;
        s->built[b].system=0;
    }
    if(s->built[b].mdl && !ndis_nt_free_mdl(r,s->built[b].mdl)) return 0;
    s->built[b].mdl=0;
    uint32_t user_iosb=pe_u32(head+0x28),user_event=pe_u32(head+0x2c);
    if(user_iosb && !wr(s,user_iosb,iosb,8)) return 0;
    int32_t previous;
    if(user_event && !ndis_nt_event_set(r,user_event,1,&previous)) return 0;
    if(s->built[b].allocated) return 1;
    s->built[b].live=false;
    return ndis_nt_free(r,irp);
}
/* One walk of completing[w] up to the next completion routine call (1, the
 * call in out[4]), to the top (0, the IRP finished), or a fault (-1). */
static int irp_walk(struct ndis_nt_services *s,unsigned w,uint32_t out[4])
{
    const uint32_t irp=s->completing[w].irp;
    for(;;) {
        uint8_t head[NDIS_NT_IRP],stack[NDIS_NT_STACK_LOCATION],first[NDIS_NT_STACK_LOCATION];
        if(!rd(s,irp,head,NDIS_NT_IRP)) return -1;
        const uint8_t count=head[0x22],c=head[0x23];
        if(!count || count>8 || c!=s->completing[w].location || c>count+1u ||
           pe_u32(head+0x60)!=irp+NDIS_NT_IRP+(c-1u)*NDIS_NT_STACK_LOCATION) return -1;
        if(c==count+1u) {
            head[0x23]=(uint8_t)(count+2u);pe_put32(head+0x60,irp+NDIS_NT_IRP+(count+1u)*NDIS_NT_STACK_LOCATION);
            if(!wr(s,irp+0x23,head+0x23,1) || !wr(s,irp+0x60,head+0x60,4)) return -1;
            int b=built_index(s,irp);
            return b>=0 && irp_finish(s,b,irp)?0:-1;
        }
        const uint32_t at=irp+NDIS_NT_IRP+(c-1u)*NDIS_NT_STACK_LOCATION;
        if(!rd(s,at,stack,sizeof(stack)) || !rd(s,irp+NDIS_NT_IRP,first,sizeof(first))) return -1;
        const uint32_t status=pe_u32(head+0x18);const bool success=(int32_t)status>=0,cancel=head[0x24]!=0;
        head[0x23]=(uint8_t)(c+1u);pe_put32(head+0x60,at+NDIS_NT_STACK_LOCATION);head[0x21]=stack[3]&1u;
        s->completing[w].location=(uint8_t)(c+1u);
        if(!success && status!=s->completing[w].error) {
            s->completing[w].error=status;stack[3]|=2u;
            if(c==1) { pe_put32(stack+0x10,status); }
            else { first[3]|=2u;pe_put32(first+0x10,status);if(!wr(s,irp+NDIS_NT_IRP,first,sizeof(first))) return -1; }
        }
        if(!wr(s,irp+0x21,head+0x21,3) || !wr(s,irp+0x60,head+0x60,4)) return -1;
        const uint8_t control=stack[3];const uint32_t routine=pe_u32(stack+0x1c),context=pe_u32(stack+0x20);
        clear_location(stack);
        if(!wr(s,at,stack,sizeof(stack))) return -1;
        if((success && (control&0x40u)) || (!success && (control&0x80u)) || (cancel && (control&0x20u))) {
            uint32_t device=0;
            if(c+1u<=count && !rd(s,at+NDIS_NT_STACK_LOCATION+0x14,&device,4)) return -1;
            if(!routine) return -1;
            out[0]=routine;out[1]=device;out[2]=irp;out[3]=context;
            s->completing[w].call=true;return 1;
        }
        if(c+1u<=count && (control&1u)) {                               /* IoMarkIrpPending on the location above */
            uint8_t above;
            if(!rd(s,at+NDIS_NT_STACK_LOCATION+3,&above,1)) return -1;
            above|=1u;if(!wr(s,at+NDIS_NT_STACK_LOCATION+3,&above,1)) return -1;
        }
    }
}
/* Begin a walk at the IRP's CurrentLocation: the completing driver's. */
static int irp_walk_begin(struct ndis_nt_services *s,uint32_t irp,uint32_t result,uint8_t location)
{
    if(completing_index(s,irp)>=0) return -1;
    unsigned w=0;while(w<NDIS_NT_COMPLETING && s->completing[w].live) w++;
    if(w==NDIS_NT_COMPLETING) return -1;
    uint8_t first[NDIS_NT_STACK_LOCATION];
    if(!rd(s,irp+NDIS_NT_IRP,first,sizeof(first))) return -1;
    s->completing[w].irp=irp;s->completing[w].status=result;s->completing[w].error=(first[3]&2u)?pe_u32(first+0x10):0;
    s->completing[w].location=location;s->completing[w].live=true;s->completing[w].call=false;
    return (int)w;
}
/* ---- fx-ndis round 22: KDPC/KTIMER, the cancel lock, remove locks ----
 * ReactOS 0.4.15 ntoskrnl/ke/dpc.c KeInitializeDpc (Type DpcObject 0x13,
 * MediumImportance, routine and context), ke/timerobj.c KeInitializeTimerEx
 * (dispatcher header TimerNotificationObject 8 + Type, Size 10 ULONGs,
 * WaitListHead empty, DueTime and Period 0) and KeSetTimerEx (Dpc and Period
 * recorded in the object), io/iomgr/remlock.c. The runtime's DPC and timer
 * engine (nt_runtime.c, the one NdisMInitializeTimer uses) runs them: the
 * routine at DISPATCH_LEVEL with (Dpc, DeferredContext, SystemArgument1,
 * SystemArgument2). A driver can wait on events, not on timer objects
 * (no pack driver does). */
static uint64_t ke_initialize_dpc(struct ndis_nt_services *s,const uint32_t *a)
{
    uint8_t dpc[32]={0};
    pe_put16(dpc,0x13);dpc[3]=1;pe_put32(dpc+12,a[1]);pe_put32(dpc+16,a[2]);
    if(!a[0] || !wr(s,a[0],dpc,sizeof(dpc))) return fault(s,"nt-dpc-object");
    return ndis_nt_dpc_init(s->runtime,a[0],a[1],a[2])?0:fault(s,"nt-dpc-init");
}
static uint64_t ke_initialize_timer(struct ndis_nt_services *s,uint32_t timer,uint32_t type)
{
    uint8_t t[40]={0};
    if(type>1 || !timer) return fault(s,"nt-timer-type");
    t[0]=(uint8_t)(8u+type);t[2]=10;pe_put32(t+8,timer+8);pe_put32(t+12,timer+8);
    if(!wr(s,timer,t,sizeof(t))) return fault(s,"nt-timer-object");
    return ndis_nt_timer_init(s->runtime,timer)?0:fault(s,"nt-timer-init");
}
static uint64_t ke_set_timer(struct ndis_nt_services *s,uint32_t timer,uint32_t low,uint32_t high,uint32_t period,uint32_t dpc)
{
    bool previous=false;const int64_t due=(int64_t)((uint64_t)high<<32|low);
    if((int32_t)period<0 || s->runtime->host->irql>2 || !ndis_nt_timer_set(s->runtime,timer,due,period,dpc,&previous))
        return fault(s,"nt-timer-set");
    uint32_t fields[2]={dpc,period};
    if(!wr(s,timer+16,&low,4) || !wr(s,timer+20,&high,4) || !wr(s,timer+32,fields,8)) return fault(s,"nt-timer-object");
    return previous;
}
#define REMOVE_LOCK_COMMON 24u          /* IO_REMOVE_LOCK in free builds */
#define REMOVE_LOCK_CHECKED 88u         /* with IO_REMOVE_LOCK_DBG_BLOCK (checked builds) */
#define NT_DELETE_PENDING 0xc0000056u
static uint64_t remove_lock(struct ndis_nt_services *s,uint32_t op,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    uint8_t common[8];int32_t previous;
    if(!a[0]) return op==OP_REMOVE_LOCK_INIT?0:fault(s,"nt-remove-lock");
    if(op==OP_REMOVE_LOCK_INIT) {
        /* Other sizes initialise nothing, as ReactOS's switch. The checked
         * block keeps no tracking entries: its holders are counted only. */
        if(a[4]!=REMOVE_LOCK_COMMON && a[4]!=REMOVE_LOCK_CHECKED) return 0;
        if(r->host->irql) return fault(s,"nt-remove-lock-irql");
        uint8_t init[8]={0,0,0,0,1,0,0,0};
        if(!wr(s,a[0],init,8)) return fault(s,"nt-remove-lock");
        if(a[4]==REMOVE_LOCK_CHECKED) {
            uint8_t dbg[64]={0};uint64_t ticks=(uint64_t)a[2]*600000000ull*10000u; /* KeQueryTimeIncrement() 10000 */
            pe_put32(dbg,0x434f4c52u);pe_put32(dbg+4,a[3]);pe_put32(dbg+8,(uint32_t)ticks);pe_put32(dbg+12,(uint32_t)(ticks>>32));
            pe_put32(dbg+16,a[1]);
            if(!wr(s,a[0]+REMOVE_LOCK_COMMON,dbg,sizeof(dbg))) return fault(s,"nt-remove-lock");
        }
        return ndis_nt_event_init(r,a[0]+8,false,0,1)?0:fault(s,"nt-remove-lock-event");
    }
    if(!rd(s,a[0],common,8)) return fault(s,"nt-remove-lock");
    int32_t count=(int32_t)pe_u32(common+4);
    if(op==OP_REMOVE_LOCK_ACQUIRE) {
        if(count<0 || count==INT32_MAX) return fault(s,"nt-remove-lock-count");
        if(!common[0]) { pe_put32(common+4,(uint32_t)(count+1));return wr(s,a[0]+4,common+4,4)?0:fault(s,"nt-remove-lock"); }
        /* Removed: incremented and decremented again; back at zero the
         * remove event is signalled (ReactOS IoAcquireRemoveLockEx). */
        if(!count && !ndis_nt_event_set(r,a[0]+8,1,&previous)) return fault(s,"nt-remove-lock-event");
        return NT_DELETE_PENDING;
    }
    if(op==OP_REMOVE_LOCK_RELEASE) {
        if(count<=0) return fault(s,"nt-remove-lock-count");
        pe_put32(common+4,(uint32_t)(count-1));
        if(!wr(s,a[0]+4,common+4,4)) return fault(s,"nt-remove-lock");
        return count==1 && !ndis_nt_event_set(r,a[0]+8,1,&previous)?fault(s,"nt-remove-lock-event"):0;
    }
    /* IoReleaseRemoveLockAndWaitEx: PASSIVE_LEVEL; the caller's hold and the
     * initial count go, then it waits until every other holder released. */
    if(r->host->irql || count<2) return fault(s,"nt-remove-lock-wait");
    common[0]=1;pe_put32(common+4,(uint32_t)(count-2));
    if(!wr(s,a[0],common,8)) return fault(s,"nt-remove-lock");
    if(count==2) return 0;
    uint32_t event=a[0]+8;
    return ndis_nt_wait_begin(r,&event,1,false,0,false);
}
/* The loop operation: phase 0 IofCallDriver(device, irp), 2
 * IofCompleteRequest(irp, boost), 1 the routine of the last call returned
 * (status, irp). The next call goes to arguments+12. */
static uint64_t irp_loop(struct ndis_nt_services *s,const uint32_t *a,uint32_t arguments)
{
    struct ndis_nt_runtime *r=s->runtime;
    int w=-1;
    if(a[0]==1) {
        w=completing_index(s,a[2]);
        if(w<0 || !s->completing[w].call) return fault(s,"nt-irp-completion-state");
        s->completing[w].call=false;
        if(a[1]==NT_MORE_PROCESSING) { s->completing[w].live=false;return s->completing[w].status; }
        if(built_index(s,a[2])<0) return fault(s,"nt-irp-completion-freed");
    } else if(a[0]==2) {
        const uint32_t irp=a[1];
        if(r->host->irql>2) return fault(s,"nt-irp-irql");
        for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->irp[i].live && s->irp[i].address==irp &&
            s->irp[i].generation==r->host->generation) {
            /* An upper-edge IRP the host produced (ndis_nt_irp_register). */
            for(unsigned k=0;k<NDIS_NT_OBJECTS;k++) if(r->lock[k].held) return fault(s,"nt-irp-spinlock");
            uint32_t status[2];
            if(!rd(s,s->irp[i].status_address,status,8) || status[0]==0x103 ||
               status[1]>s->irp[i].maximum_information) return fault(s,"nt-irp-status");
            void (*complete)(void *,int32_t,uint32_t)=s->irp[i].complete;void *ctx=s->irp[i].context;
            s->irp[i].live=false;complete(ctx,(int32_t)status[0],status[1]);return 0;
        }
        uint8_t head[NDIS_NT_IRP];
        if(built_index(s,irp)<0) return fault(s,"nt-irp-not-owned");
        if(!rd(s,irp,head,NDIS_NT_IRP)) return fault(s,"nt-irp-read");
        if(head[0x23]>head[0x22]+1u || !head[0x23]) return fault(s,"nt-irp-multiple-complete");
        w=irp_walk_begin(s,irp,0,head[0x23]);
        if(w<0) return fault(s,"nt-irp-completion-reentry");
    } else if(a[0]==0) {
        const uint32_t device=a[1],irp=a[2];
        int b=built_index(s,irp);
        if(b<0) return fault(s,"nt-irp-not-built");
        /* Round 21: the file system's device (file objects) takes no IRP. */
        if(!device || (device!=r->device_pdo && (!s->fs_device || device!=s->fs_device)) || r->host->irql>2)
            return fault(s,"nt-irp-device");
        if(completing_index(s,irp)>=0) return fault(s,"nt-irp-completion-reentry");
        uint8_t head[NDIS_NT_IRP];
        if(!rd(s,irp,head,NDIS_NT_IRP)) return fault(s,"nt-irp-read");
        uint8_t count=head[0x22],location=head[0x23];
        if(location<2 || location>count+1u || pe_u32(head+0x60)!=irp+NDIS_NT_IRP+(location-1u)*NDIS_NT_STACK_LOCATION)
            return fault(s,"nt-irp-stack"); /* NO_MORE_IRP_STACK_LOCATIONS on Windows */
        /* IofCallDriver: the next location becomes current, its DeviceObject set. */
        location--;uint32_t at=irp+NDIS_NT_IRP+(location-1u)*NDIS_NT_STACK_LOCATION;
        uint8_t stack[NDIS_NT_STACK_LOCATION];
        if(!rd(s,at,stack,sizeof(stack))) return fault(s,"nt-irp-read");
        pe_put32(stack+0x14,device);head[0x23]=location;pe_put32(head+0x60,at);
        if(!wr(s,at+0x14,stack+0x14,4) || !wr(s,irp+0x23,head+0x23,1) || !wr(s,irp+0x60,head+0x60,4)) return fault(s,"nt-irp-write");
        uint32_t status=pe_u32(head+0x18),information=pe_u32(head+0x1c);
        if(device!=r->device_pdo) { status=0xc0000010u;information=0; }
        else if(!pdo_dispatch(s,stack,&status,&information)) return fault(s,"nt-irp-buffer");
        uint32_t iosb[2]={status,information};
        if(!wr(s,irp+0x18,iosb,8)) return fault(s,"nt-irp-status");
        /* The PDO completes it: IofCompleteRequest from its location. */
        w=irp_walk_begin(s,irp,status,location);
        if(w<0) return fault(s,"nt-irp-completion-reentry");
    } else return fault(s,"nt-irp-loop-phase");
    uint32_t call[4];
    int step=irp_walk(s,(unsigned)w,call);
    if(step<0) { s->completing[w].live=false;return fault(s,"nt-irp-completion"); }
    if(step==1) return wr(s,arguments+12,call,16)?(uint64_t)1<<32:fault(s,"nt-irp-completion-call");
    s->completing[w].live=false;return s->completing[w].status;
}
/* ---- fx-ndis round 20: ZwOpenKey / ZwQueryValueKey -------------------
 * The view the host contract scopes them to (ND11): the installed package's
 * service key, \Registry\Machine\System\CurrentControlSet\Services\<service>
 * and the keys below it ("service/" values; the RegistryPath DriverEntry
 * receives names it). Any other key is STATUS_OBJECT_NAME_NOT_FOUND.
 * Statuses and buffer rules: ReactOS 0.4.15 ntoskrnl/config/ntapi.c
 * NtOpenKey/NtQueryValueKey and cmvalche.c CmpQueryKeyValueData (Basic,
 * Full, Partial and the Align64 forms; STATUS_BUFFER_TOO_SMALL below the
 * fixed part, STATUS_BUFFER_OVERFLOW with what fits and the full
 * ResultLength). Strings are returned in UTF-16 as NT stores them. */
#define NT_NAME_NOT_FOUND 0xc0000034u
#define NT_BUFFER_TOO_SMALL 0xc0000023u
#define NT_BUFFER_OVERFLOW 0x80000005u
static const char service_root[]="\\REGISTRY\\MACHINE\\SYSTEM\\CURRENTCONTROLSET\\SERVICES";
static int key_index(struct ndis_nt_services *s,uint32_t handle)
{ for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->key[i].live && s->key[i].value==handle) return (int)i;return -1; }
/* Does "service/<path>" name a key of the installed view? */
static bool service_key(const struct ndp_manifest *m,const char *path)
{
    if(!path[0]) return true;
    size_t n=strlen(path);
    for(unsigned i=0;m && i<m->parameter_count;i++) {
        struct ndp_value_view v;
        if(!ndp_value_at(m,i,&v) || strncmp(v.key,"service/",8)) continue;
        if(ciuki_ndis_ansi_compare(v.key+8,path,1) && (!v.key[8+n] || v.key[8+n]=='\\')) return true;
    }
    return false;
}
static uint64_t zw_open_key(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    uint32_t attrs[6];struct ndis_nt_string name;uint16_t text[256];
    if(r->host->irql) return fault(s,"nt-registry-irql");
    if(!rd(s,a[2],attrs,24) || attrs[0]!=24 || !rd(s,attrs[2],&name,8) || (name.length&1) || name.length>name.maximum ||
       name.length>sizeof(text) || (name.length && !rd(s,name.buffer,text,name.length))) return fault(s,"nt-registry-arguments");
    char ansi[256],path[128];size_t produced,required;
    /* A name the system code page cannot represent names no key of the view. */
    bool representable=ciuki_ansi_from_utf16(ciuki_system_ansi_page(),text,name.length/2,ansi,sizeof(ansi)-1,
                                             &produced,&required)==CIUKI_ANSI_OK;
    if(!representable) produced=0;
    ansi[produced]=0;
    uint32_t status=NT_NAME_NOT_FOUND;path[0]=0;
    const char *service=s->parameters?s->parameters->service:"";
    if(attrs[1]) {                                                          /* relative to an open key */
        int k=key_index(s,attrs[1]);
        if(k<0) status=0xc0000008u;                                         /* STATUS_INVALID_HANDLE */
        else if(!representable) status=NT_NAME_NOT_FOUND;
        else if(produced && ansi[0]!='\\' && strlen(s->key[k].path)+1+produced<sizeof(path)) {
            size_t base=strlen(s->key[k].path);memcpy(path,s->key[k].path,base);
            if(base) path[base++]='\\';
            memcpy(path+base,ansi,produced+1);status=0;
        } else if(!produced) { memcpy(path,s->key[k].path,strlen(s->key[k].path)+1);status=0; }
    } else if(representable && service[0] && ciuki_ndis_ansi_compare(ansi,service_root,1) && ansi[sizeof(service_root)-1]=='\\') {
        const char *rest=ansi+sizeof(service_root);size_t n=strlen(service); /* past the separator */
        if(ciuki_ndis_ansi_compare(rest,service,1) && (!rest[n] || (rest[n]=='\\' && rest[n+1]))) {
            const char *below=rest[n]?rest+n+1:"";
            if(strlen(below)<sizeof(path)) { memcpy(path,below,strlen(below)+1);status=0; }
        }
    }
    /* Components: no empty ones, "." or "..". */
    for(const char *c=path;!status && *c;) {
        const char *e=c;while(*e && *e!='\\') e++;
        if(e==c || (e-c==1 && c[0]=='.') || (e-c==2 && c[0]=='.' && c[1]=='.')) status=NT_NAME_NOT_FOUND;
        c=*e?e+1:e;
        if(*e && !*c) status=NT_NAME_NOT_FOUND;
    }
    if(!status && !service_key(s->parameters,path)) status=NT_NAME_NOT_FOUND;
    uint32_t handle=0;
    if(!status) {
        unsigned slot=0;while(slot<NDIS_NT_OBJECTS && s->key[slot].live) slot++;
        if(slot==NDIS_NT_OBJECTS || s->next_handle==UINT32_MAX) status=0xc000009au;
        else { handle=++s->next_handle;s->key[slot].value=handle;s->key[slot].live=true;
               memcpy(s->key[slot].path,path,strlen(path)+1); }
    }
    if(!wr(s,a[0],&handle,4)) return fault(s,"nt-registry-output");
    return status;
}
/* The NT form of a stored value: REG_SZ, REG_EXPAND_SZ and REG_MULTI_SZ as
 * UTF-16 (each ANSI byte one unit), other types as stored. */
static uint32_t nt_value_bytes(const struct ndp_value_view *v)
{ return v->type==NDP_STRING || v->type==NDP_EXPAND_STRING || v->type==NDP_MULTI_STRING?v->bytes*2:v->bytes; }
static int nt_value_write(struct ndis_nt_services *s,uint32_t at,const struct ndp_value_view *v,uint32_t bytes)
{
    bool wide=v->type==NDP_STRING || v->type==NDP_EXPAND_STRING || v->type==NDP_MULTI_STRING;
    uint8_t chunk[256];
    for(uint32_t done=0;done<bytes;) {
        uint32_t n=bytes-done>sizeof(chunk)?(uint32_t)sizeof(chunk):bytes-done;
        for(uint32_t i=0;i<n;i++) {
            uint32_t k=done+i;
            if(!wide) { chunk[i]=v->data[k];continue; }
            uint16_t unit;size_t produced,required;
            if(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),v->data+k/2,1,&unit,2,&produced,&required)!=CIUKI_ANSI_OK) return 0;
            chunk[i]=(uint8_t)(k&1?unit>>8:unit&0xffu);
        }
        if(!wr(s,at+done,chunk,n)) return 0;
        done+=n;
    }
    return 1;
}
static int name_write(struct ndis_nt_services *s,uint32_t at,const char *name,uint32_t bytes)
{
    struct ndp_value_view v={0,0,NDP_STRING,(uint32_t)strlen(name),(const uint8_t *)name};
    return nt_value_write(s,at,&v,bytes);
}
static uint64_t zw_query_value_key(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(r->host->irql) return fault(s,"nt-registry-irql");
    int k=key_index(s,a[0]);
    if(k<0) return 0xc0000008u;
    struct ndis_nt_string name;uint16_t text[256];char ansi[260];size_t produced,required;
    if(!rd(s,a[1],&name,8) || (name.length&1) || name.length>sizeof(text) ||
       (name.length && !rd(s,name.buffer,text,name.length))) return fault(s,"nt-registry-arguments");
    if(a[2]>4) return 0xc000000du;                                         /* STATUS_INVALID_PARAMETER */
    struct ndp_value_view v;bool found=false;
    if(ciuki_ansi_from_utf16(ciuki_system_ansi_page(),text,name.length/2,ansi,sizeof(ansi)-1,&produced,&required)==CIUKI_ANSI_OK) {
        ansi[produced]=0;char key[136];
        size_t base=strlen(s->key[k].path);memcpy(key,"service/",8);memcpy(key+8,s->key[k].path,base+1);
        for(unsigned i=0;s->parameters && i<s->parameters->parameter_count && !found;i++)
            if(ndp_value_at(s->parameters,i,&v) && v.type!=NDP_PRIVATE_KEY && ciuki_ndis_ansi_compare(v.key,key,0) &&
               ciuki_ndis_ansi_compare(v.name,ansi,0) && ndp_value_valid(v.type,v.data,v.bytes)) found=true;
    }
    if(!found) return NT_NAME_NOT_FOUND;
    uint32_t data=nt_value_bytes(&v),name_bytes=(uint32_t)strlen(v.name)*2,size,minimum,status=0;
    uint32_t length=a[4],out=a[3],header[5]={0,v.type,0,0,0};
    unsigned fields;
    if(a[2]==0) { minimum=12;size=minimum+name_bytes;header[2]=name_bytes;fields=3; }
    else if(a[2]==1 || a[2]==3) {
        minimum=20;size=minimum+name_bytes;uint32_t offset=size,aligned=offset;
        if(data) { aligned=a[2]==3?(offset+7u)&~7u:(offset+3u)&~3u;size=aligned+data; }
        header[2]=data?aligned:UINT32_MAX;header[3]=data;header[4]=name_bytes;fields=5;
    } else if(a[2]==2) { minimum=12;size=minimum+data;header[2]=data;fields=3; }
    else { minimum=8;size=minimum+data;header[0]=v.type;header[1]=data;fields=2; } /* PartialAlign64: Type, DataLength */
    if(!wr(s,a[5],&size,4)) return fault(s,"nt-registry-output");
    if(length<minimum) return NT_BUFFER_TOO_SMALL;
    if(!wr(s,out,header,fields*4)) return fault(s,"nt-registry-output");
    if(a[2]==0 || a[2]==1 || a[2]==3) {
        uint32_t n=name_bytes;if(length-minimum<n) { n=length-minimum;status=NT_BUFFER_OVERFLOW; }
        if(!name_write(s,out+minimum,v.name,n)) return fault(s,"nt-registry-output");
    }
    if(a[2]!=0 && data) {
        uint32_t at=a[2]==1 || a[2]==3?header[2]:minimum,n=length>at?length-at:0;
        if(n<data) status=NT_BUFFER_OVERFLOW;else n=data;
        if(!nt_value_write(s,out+at,&v,n)) return fault(s,"nt-registry-output");
    }
    return status;
}
/* ---- fx-ndis round 20: contiguous memory --------------------------------
 * MmAllocateContiguousMemorySpecifyCache(NumberOfBytes, Lowest, Highest,
 * BoundaryAddressMultiple (PHYSICAL_ADDRESS each), CacheType) (Microsoft
 * wdm; ReactOS 0.4.15 ntoskrnl/mm/ARM3/contmem.c): page-aligned, physically
 * contiguous memory inside [Lowest, Highest] that crosses no multiple of
 * the boundary (0: none), or NULL; IRQL <= DISPATCH_LEVEL. It comes from
 * the host's pool (each run is physically contiguous) and is pinned for
 * device access. The pool is write-back. fx-ndis round 21 (lead decision
 * 2): every MEMORY_CACHING_TYPE (MmNonCached 0, MmCached 1,
 * MmWriteCombined 2, MmHardwareCoherentCached 3, MmNonCachedUnordered 4,
 * MmUSWCCached 5) is served write-back, as NdisMAllocateSharedMemory's
 * Cached FALSE (ndis_services.c shared_allocate: x86 DMA is
 * cache-coherent; no UC alias of the direct map); MmMaximumCacheType and
 * above are invalid (NULL). MmFreeContiguousMemorySpecifyCache frees a block this host
 * allocated; MmGetPhysicalAddress translates an address of the host's pool
 * (0 for any other address, as for an unmapped one). */
static uint64_t contiguous_allocate(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(r->host->irql>2) return fault(s,"nt-contiguous-irql");
    uint64_t low=(uint64_t)a[2]<<32|a[1],high=(uint64_t)a[4]<<32|a[3],boundary=(uint64_t)a[6]<<32|a[5];
    uint32_t bytes=a[0],cache=a[7];
    unsigned slot=0;while(slot<NDIS_NT_OBJECTS && s->contiguous[slot].live) slot++;
    if(!bytes || bytes>0x7ffff000u || cache>5 || slot==NDIS_NT_OBJECTS || (boundary && bytes>boundary)) return 0;
    bytes=(bytes+4095u)&~4095u;
    uint32_t at=ndis_nt_pool_aligned(r,0,bytes,0x746e6f43,4096),physical=0; /* 'Cont' */
    if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
    if(!at) return 0;
    uint64_t last;
    if(!ndis_nt_pool_physical(r,at,bytes,&physical,NULL) || physical<low || (last=(uint64_t)physical+bytes-1)>high ||
       (boundary && physical/boundary!=last/boundary)) { (void)ndis_nt_free(r,at);return 0; }
    struct mm_pin pin={.generation=r->host->generation,.first_pfn=physical/4096,.pages=bytes/4096,
                       .direction=MM_PIN_BIDIRECTIONAL,.alignment=1,.address_mask=UINT32_MAX};
    if(!mm_pin || mm_pin(&pin)) { (void)ndis_nt_free(r,at);return 0; }
    s->contiguous[slot].pin=pin;s->contiguous[slot].address=at;s->contiguous[slot].bytes=bytes;s->contiguous[slot].live=true;
    return at;
}
static uint64_t contiguous_free(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(r->host->irql>2) return fault(s,"nt-contiguous-irql");
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->contiguous[i].live && s->contiguous[i].address==a[0]) {
        if(((a[1]+4095u)&~4095u)!=s->contiguous[i].bytes || !mm_unpin ||
           mm_unpin(&s->contiguous[i].pin,r->host->generation) || !ndis_nt_free(r,a[0])) return fault(s,"nt-contiguous-free");
        s->contiguous[i].live=false;return 0;
    }
    return fault(s,"nt-contiguous-foreign");
}
/* ---- fx-ndis round 21: the IRP/PnP-notification group, IoGetDeviceProperty,
 * the error log -----------------------------------------------------------
 * ReactOS 0.4.15 ntoskrnl/io/iomgr/irp.c (IoAllocateIrp, IoFreeIrp,
 * IoCancelIrp, IoBuildDeviceIoControlRequest, IopCompleteRequest),
 * io/iomgr/file.c and device.c (IoGetRelatedDeviceObject), ob/obref.c
 * (ObReferenceObjectByHandle), io/pnpmgr/pnpnotify.c (IoRegister/
 * UnregisterPlugPlayNotification), io/pnpmgr/pnpmgr.c (IoGetDeviceProperty),
 * io/iomgr/error.c (IoAllocate/WriteErrorLogEntry), ke/eventobj.c
 * (KeClearEvent); x86 layouts from sdk/include/xdk/iotypes.h. The pack's
 * users: Novatel Wireless nw01ndis/NWU530/NWVNdis.sys (IOCTLs to the
 * Novatel USB bus driver they open through a device interface), NVIDIA
 * nvefd*.sys (IoGetDeviceProperty), Intel ANS (the error log). The isolated
 * host has no other driver: an interface never arrives, a device path never
 * opens, and the only devices are the PCI PDO, NDIS's FDO and the file
 * system the host's package files lie on. */
/* Bounded text without the kernel formatter (the host model links this
 * file alone): literal pieces, uppercase hex of a fixed width, decimal. */
struct nt_text { char *out;unsigned cap,at; };
static void tx_s(struct nt_text *t,const char *text) { for(;*text;text++) if(t->at+1<t->cap) t->out[t->at++]=*text;t->out[t->at]=0; }
static void tx_x(struct nt_text *t,uint32_t value,unsigned digits)
{ while(digits--) { unsigned d=(value>>(digits*4))&15u;char c[2]={(char)(d<10?'0'+d:'A'+d-10),0};tx_s(t,c); } }
static void tx_u(struct nt_text *t,uint32_t value)
{ char d[12];unsigned n=0;do { d[n++]=(char)('0'+value%10);value/=10; } while(value);while(n) { char c[2]={d[--n],0};tx_s(t,c); } }
#define NT_STATUS_INVALID_DEVICE_REQUEST 0xc0000010u
#define NT_STATUS_INSUFFICIENT_RESOURCES 0xc000009au
/* IoInitializeIrp's record: Type 6, Size, StackCount, CurrentLocation one
 * past the last, CurrentStackLocation one past the last location. */
static uint32_t irp_new(struct ndis_nt_services *s,unsigned stacks,unsigned *index)
{
    struct ndis_nt_runtime *r=s->runtime;
    unsigned slot=0;while(slot<NDIS_NT_OBJECTS && s->built[slot].live) slot++;
    uint32_t bytes=NDIS_NT_IRP+stacks*NDIS_NT_STACK_LOCATION;
    uint32_t irp=slot<NDIS_NT_OBJECTS?ndis_nt_pool(r,0,bytes,0x20707249):0;  /* 'Irp ' */
    if(!irp) return 0;
    uint8_t head[NDIS_NT_IRP]={0},zero[NDIS_NT_STACK_LOCATION]={0};
    pe_put16(head,6);pe_put16(head+2,(uint16_t)bytes);head[0x22]=(uint8_t)stacks;head[0x23]=(uint8_t)(stacks+1);
    pe_put32(head+0x60,irp+bytes);
    if(!wr(s,irp,head,NDIS_NT_IRP)) return 0;
    for(unsigned i=0;i<stacks;i++) if(!wr(s,irp+NDIS_NT_IRP+i*NDIS_NT_STACK_LOCATION,zero,sizeof(zero))) return 0;
    s->built[slot]=(__typeof__(s->built[0])){.address=irp,.live=true};*index=slot;return irp;
}
/* IoAllocateIrp(StackSize, ChargeQuota): NULL when none can be had. */
static uint64_t io_allocate_irp(struct ndis_nt_services *s,const uint32_t *a)
{
    unsigned stacks=a[0]&0xffu,index;
    if(s->runtime->host->irql>2) return fault(s,"nt-irp-allocate-irql");
    if(!stacks || stacks>8) return 0;
    uint32_t irp=irp_new(s,stacks,&index);
    if(!ndis_host_live(s->runtime->host)) return NDIS_NT_CANCELLED;
    if(irp) s->built[index].allocated=true;
    return irp;
}
static uint64_t io_free_irp(struct ndis_nt_services *s,uint32_t irp)
{
    int b=built_index(s,irp);
    if(b<0 || !s->built[b].allocated) return fault(s,"nt-irp-free-foreign");
    s->built[b].live=false;return ndis_nt_free(s->runtime,irp)?0:fault(s,"nt-irp-free");
}
/* IoCancelIrp: Irp->Cancel set, the cancel routine taken. Every IRP this
 * host sends completes inside IofCallDriver, so none is pending: FALSE. A
 * cancel routine the driver set itself would be called back into the
 * driver; not provided: a contained fault. */
static uint64_t io_cancel_irp(struct ndis_nt_services *s,uint32_t irp)
{
    uint8_t cancel=1;uint32_t routine;
    if(built_index(s,irp)<0 || s->runtime->host->irql>2) return fault(s,"nt-irp-cancel-foreign");
    if(!rd(s,irp+0x38,&routine,4) || !wr(s,irp+0x24,&cancel,1)) return fault(s,"nt-irp-cancel");
    return routine?fault(s,"nt-irp-cancel-routine"):0;
}
/* IoBuildDeviceIoControlRequest(Code, Device, In, InLength, Out, OutLength,
 * Internal, Event, IoStatusBlock). Transfer type from the code's low bits:
 * METHOD_BUFFERED one system buffer of the larger length holding the input
 * (IRP_BUFFERED_IO|IRP_DEALLOCATE_BUFFER, IRP_INPUT_OPERATION with an
 * output); METHOD_IN/OUT_DIRECT the input in a system buffer and an MDL of
 * the output (the host's pool only: other memory cannot be described, NULL
 * as an MmProbeAndLockPages failure gives); METHOD_NEITHER the caller's
 * pointers. */
static uint64_t io_build_ioctl(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    uint8_t device[NDIS_NT_DEVICE_OBJECT];unsigned index;
    if(r->host->irql || !rd(s,a[1],device,NDIS_NT_DEVICE_OBJECT) || pe_u16(device)!=3) return fault(s,"nt-ioctl-device");
    uint8_t stacks=device[0x30];
    if(!stacks || stacks>8) return fault(s,"nt-ioctl-device");
    uint32_t irp=irp_new(s,stacks,&index),method=a[0]&3u,system=0,system_bytes=0,mdl=0,flags=0;
    if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
    if(!irp) return 0;
    if(method==0) system_bytes=a[3]>a[5]?a[3]:a[5];
    else if(method!=3 && a[2]) system_bytes=a[3];
    if(system_bytes) {
        system=ndis_nt_pool(r,0,system_bytes,0x666f7542);  /* 'Bufo' */
        uint8_t chunk[256];
        for(uint32_t at=0;system && a[2] && at<a[3];) {
            uint32_t n=a[3]-at>sizeof(chunk)?(uint32_t)sizeof(chunk):a[3]-at;
            if(!rd(s,a[2]+at,chunk,n) || !wr(s,system+at,chunk,n)) return fault(s,"nt-ioctl-input");
            at+=n;
        }
        flags=0x30u;                                                   /* IRP_BUFFERED_IO|IRP_DEALLOCATE_BUFFER */
        if(method==0 && a[4]) flags|=0x40u;                            /* IRP_INPUT_OPERATION */
    }
    if((method==1 || method==2) && a[4] && a[5]) mdl=ndis_nt_mdl(r,a[4],a[5]);
    if((system_bytes && !system) || ((method==1 || method==2) && a[4] && a[5] && !mdl)) {
        if(system) (void)ndis_nt_free(r,system);
        s->built[index].live=false;(void)ndis_nt_free(r,irp);return 0;
    }
    uint8_t head[NDIS_NT_IRP],next[NDIS_NT_STACK_LOCATION]={0};
    if(!rd(s,irp,head,NDIS_NT_IRP)) return fault(s,"nt-ioctl-write");
    pe_put32(head+4,mdl);pe_put32(head+8,flags);pe_put32(head+0xc,system);
    pe_put32(head+0x28,a[8]);pe_put32(head+0x2c,a[7]);pe_put32(head+0x3c,method==1 || method==2?0:a[4]);
    next[0]=(uint8_t)((a[6]&0xffu)?0x0f:0x0e);                          /* IRP_MJ_(INTERNAL_)DEVICE_CONTROL */
    pe_put32(next+4,a[5]);pe_put32(next+8,a[3]);pe_put32(next+0xc,a[0]);if(method==3) pe_put32(next+0x10,a[2]);
    if(!wr(s,irp,head,NDIS_NT_IRP) || !wr(s,irp+NDIS_NT_IRP+(stacks-1u)*NDIS_NT_STACK_LOCATION,next,sizeof(next)))
        return fault(s,"nt-ioctl-write");
    s->built[index].event=a[7];s->built[index].iosb=a[8];s->built[index].system=system;
    s->built[index].system_bytes=system_bytes;s->built[index].mdl=mdl;s->built[index].input=(flags&0x40u)!=0;
    return irp;
}
static int file_object_index(struct ndis_nt_services *s,uint32_t object)
{ for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->file_object[i].live && s->file_object[i].address==object) return (int)i;return -1; }
/* The device the host's package files lie on: FILE_DEVICE_DISK_FILE_SYSTEM,
 * one stack location, no dispatch (IofCallDriver completes every IRP sent
 * to it with STATUS_INVALID_DEVICE_REQUEST). */
static uint32_t fs_device(struct ndis_nt_services *s)
{
    if(s->fs_device) return s->fs_device;
    uint8_t device[NDIS_NT_DEVICE_OBJECT];ndis_nt_device_object(device,1,8,0,0);
    uint32_t at=ndis_nt_pool(s->runtime,0,NDIS_NT_DEVICE_OBJECT,0x76654446);  /* 'FDev' */
    if(at && !wr(s,at,device,NDIS_NT_DEVICE_OBJECT)) return 0;
    return s->fs_device=at;
}
/* ObReferenceObjectByHandle(Handle, DesiredAccess, ObjectType, AccessMode,
 * Object, HandleInformation). The handles this host issues for objects are
 * ZwOpenFile's: the FILE_OBJECT (Type 5, Size 0x70, DeviceObject the file
 * system's) is made at the first reference, with one reference per call;
 * ObfDereferenceObject releases it. A type other than IoFileObjectType (or
 * NULL) is STATUS_OBJECT_TYPE_MISMATCH, an unknown handle (registry keys
 * included: no key object is modelled) STATUS_INVALID_HANDLE, *Object NULL. */
static uint64_t ob_reference_by_handle(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;uint32_t none=0;
    if(r->host->irql>1 || !a[4]) return fault(s,"nt-object-reference-arguments");
    int h=-1;for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->handle[i].live && s->handle[i].value==a[0]) h=(int)i;
    uint32_t status=h<0?0xc0000008u:a[2] && a[2]!=s->file_type?0xc0000024u:0;
    if(!status && !s->file_type) status=0xc0000024u;
    int f=-1;
    if(!status) {
        for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->file_object[i].live && s->file_object[i].handle==a[0]) f=(int)i;
        if(f<0) {
            unsigned slot=0;while(slot<NDIS_NT_OBJECTS && s->file_object[slot].live) slot++;
            uint32_t device=fs_device(s),at=slot<NDIS_NT_OBJECTS && device?ndis_nt_pool(r,0,0x70,0x656c6946):0; /* 'File' */
            if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
            uint8_t object[0x70]={0};pe_put16(object,5);pe_put16(object+2,0x70);pe_put32(object+4,device);
            if(!at) status=NT_STATUS_INSUFFICIENT_RESOURCES;
            else if(!wr(s,at,object,sizeof(object))) return fault(s,"nt-object-write");
            else { s->file_object[slot]=(__typeof__(s->file_object[0])){at,0,a[0],true};f=(int)slot; }
        }
    }
    if(status) return wr(s,a[4],&none,4)?status:fault(s,"nt-object-output");
    if(s->file_object[f].references==UINT32_MAX) return fault(s,"nt-object-overflow");
    s->file_object[f].references++;
    uint32_t info[2]={0,s->handle[h].access};
    if(!wr(s,a[4],&s->file_object[f].address,4) || (a[5] && !wr(s,a[5],info,8))) return fault(s,"nt-object-output");
    return 0;
}
/* ObfDereferenceObject/ObfReferenceObject of a FILE_OBJECT this host made;
 * 1 when handled (count in *count), 0 when the object is not one. */
static int file_object_reference(struct ndis_nt_services *s,uint32_t object,bool add,uint32_t *count)
{
    int f=file_object_index(s,object);
    if(f<0) return 0;
    if(add) { if(s->file_object[f].references==UINT32_MAX) return -1;s->file_object[f].references++; }
    else {
        if(!s->file_object[f].references) return -1;
        if(!--s->file_object[f].references) { s->file_object[f].live=false;if(!ndis_nt_free(s->runtime,object)) return -1; }
    }
    *count=s->file_object[f].live?s->file_object[f].references:0;return 1;
}
static uint64_t io_related_device(struct ndis_nt_services *s,uint32_t object)
{
    if(file_object_index(s,object)<0) return fault(s,"nt-file-object-foreign");
    return s->fs_device;
}
/* IoRegisterPlugPlayNotification(Category, Flags, Data, DriverObject,
 * Callback, Context, Entry). EventCategoryHardwareProfileChange (1) and
 * EventCategoryDeviceInterfaceChange (2, Data the interface class GUID) are
 * registered; no device interface exists or arrives in the isolated host,
 * so PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES calls nothing.
 * EventCategoryTargetDeviceChange (3, Data a FILE_OBJECT): the target
 * device relation is asked of the file's device, the file system, which
 * answers STATUS_INVALID_DEVICE_REQUEST. Other categories:
 * STATUS_NOT_SUPPORTED, as ReactOS. */
static uint64_t io_register_pnp(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(r->host->irql || !a[6] || !ntimage_executable(r->host->image,a[4])) return fault(s,"nt-pnp-register-arguments");
    if(a[0]==3) return file_object_index(s,a[2])<0?fault(s,"nt-pnp-target-foreign"):NT_STATUS_INVALID_DEVICE_REQUEST;
    if(a[0]!=1 && a[0]!=2) return 0xc00000bbu;
    uint8_t guid[16];
    if(a[0]==2 && !rd(s,a[2],guid,16)) return fault(s,"nt-pnp-guid");
    unsigned slot=0;while(slot<NDIS_NT_OBJECTS && s->pnp[slot].live) slot++;
    uint32_t entry=slot<NDIS_NT_OBJECTS?ndis_nt_pool(r,0,16,0x746f4e50):0;  /* 'PNot' */
    if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
    if(!entry) return NT_STATUS_INSUFFICIENT_RESOURCES;
    s->pnp[slot]=(__typeof__(s->pnp[0])){entry,a[0],a[4],a[5],true};
    return wr(s,a[6],&entry,4)?0:fault(s,"nt-pnp-output");
}
static uint64_t io_unregister_pnp(struct ndis_nt_services *s,uint32_t entry)
{
    if(s->runtime->host->irql) return fault(s,"nt-pnp-irql");
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->pnp[i].live && s->pnp[i].entry==entry) {
        s->pnp[i].live=false;return ndis_nt_free(s->runtime,entry)?0:fault(s,"nt-pnp-free");
    }
    return fault(s,"nt-pnp-foreign");
}
/* IoAllocateErrorLogEntry(IoObject, EntrySize): an IO_ERROR_LOG_PACKET of
 * EntrySize bytes (0x30 to ERROR_LOG_MAXIMUM_SIZE, 240), zeroed, for a
 * device or driver object; NULL otherwise or when none can be had.
 * IoWriteErrorLogEntry: the packet goes to the system log (CiukiOS's kernel
 * log, one sanitized line: the Event Viewer's fields) and is freed. */
static uint64_t io_allocate_error_log(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;uint16_t type=0;
    uint32_t bytes=a[1]&0xffu;
    if(r->host->irql>2) return fault(s,"nt-error-log-irql");
    if(!a[0]) return 0;
    if(!rd(s,a[0],&type,2)) return fault(s,"nt-error-log-object");
    if((type!=3 && type!=4) || bytes<0x30 || bytes>240) return 0;
    unsigned slot=0;while(slot<NDIS_NT_OBJECTS && s->error_log[slot].live) slot++;
    bytes=(bytes+3u)&~3u;
    uint32_t at=slot<NDIS_NT_OBJECTS?ndis_nt_pool(r,0,bytes,0x676f4c45):0;    /* 'ELog' */
    if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
    if(!at) return 0;
    uint8_t zero[240]={0};
    if(!wr(s,at,zero,bytes)) return fault(s,"nt-error-log-write");
    s->error_log[slot]=(__typeof__(s->error_log[0])){at,true};return at;
}
static uint64_t io_write_error_log(struct ndis_nt_services *s,uint32_t entry)
{
    struct ndis_nt_runtime *r=s->runtime;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->error_log[i].live && s->error_log[i].address==entry) {
        uint8_t p[0x30];
        if(!rd(s,entry,p,sizeof(p))) return fault(s,"nt-error-log-read");
        if(s->debug) {
            char line[160];struct nt_text t={line,sizeof(line),0};
            tx_s(&t,"error log: code ");tx_x(&t,pe_u32(p+0xc),8);tx_s(&t," unique ");tx_x(&t,pe_u32(p+0x10),8);
            tx_s(&t," final status ");tx_x(&t,pe_u32(p+0x14),8);tx_s(&t," major ");tx_x(&t,p[0],2);
            tx_s(&t," retry ");tx_u(&t,p[1]);tx_s(&t," dump ");tx_u(&t,pe_u16(p+2)/4u);tx_s(&t," words");
            s->debug(s->context,line);
        }
        s->error_log[i].live=false;return ndis_nt_free(r,entry)?0:fault(s,"nt-error-log-free");
    }
    return fault(s,"nt-error-log-foreign");
}
/* IoGetDeviceProperty(Device, Property, BufferLength, Buffer, ResultLength)
 * of the PCI PDO, from its configuration space and location (ReactOS
 * pnpmgr.c PIP_RETURN_DATA: *ResultLength the size; a smaller buffer
 * STATUS_BUFFER_TOO_SMALL). PCI identifiers: Microsoft "Identifiers for PCI
 * Devices" (hardware IDs with SUBSYS_<subsystem ID><subsystem vendor>, the
 * compatible IDs). The class is Net with its class GUID; no friendly name,
 * manufacturer or UI number is recorded (STATUS_OBJECT_NAME_NOT_FOUND, as
 * for an absent registry value); resource lists and properties Windows XP
 * lacks: STATUS_INVALID_PARAMETER_2. NDIS's FDO or the file system:
 * STATUS_INVALID_DEVICE_REQUEST (no device node). */
static unsigned wide_ascii(uint8_t *out,unsigned at,const char *text,unsigned cap)
{
    for(const char *c=text;*c;c++) { if(at+2>cap) return cap+1;out[at++]=(uint8_t)*c;out[at++]=0; }
    if(at+2>cap) return cap+1;
    out[at++]=0;out[at++]=0;return at;
}
static uint64_t io_device_property(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(r->host->irql || !a[4]) return fault(s,"nt-device-property-arguments");
    if(a[0]!=r->device_pdo) return a[0] && (a[0]==r->device_fdo || a[0]==s->fs_device)?NT_STATUS_INVALID_DEVICE_REQUEST:
                                                                                            fault(s,"nt-device-property-device");
    uint8_t config[64]={0},out[1024];unsigned bytes=0;char text[96];
    if(!s->pci || s->pci(s->context,false,0,config,64)!=64) return fault(s,"nt-device-property-config");
    unsigned vendor=pe_u16(config),device=pe_u16(config+2),revision=config[8],sub_vendor=pe_u16(config+0x2c),sub_id=pe_u16(config+0x2e);
    unsigned base=config[0xb],sub=config[0xa],prog=config[9];
    static const char net_guid[]="{4D36E972-E325-11CE-BFC1-08002BE10318}";
    switch(a[1]) {
    case 0: {                                                          /* DeviceDescription: the INF's name */
        const char *name=s->parameters?s->parameters->name:"";size_t produced=0,required=0;
        if(!name[0]) return 0xc0000034u;
        if(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),name,strlen(name)+1,out,sizeof(out),&produced,&required)!=CIUKI_ANSI_OK)
            return 0xc0000034u;
        bytes=(unsigned)produced;break;
    }
    case 1:case 2: {                                                   /* HardwareID, CompatibleIDs */
        /* Hardware: VEN&DEV&SUBSYS&REV, VEN&DEV&SUBSYS, VEN&DEV&CC_ccsspp,
         * VEN&DEV&CC_ccss; compatible: VEN&DEV&REV, VEN&DEV, VEN&CC_ccsspp,
         * VEN&CC_ccss, VEN, CC_ccsspp, CC_ccss. */
        static const uint8_t forms[2][7]={{0x1f,0x0f,0x23,0x43,0,0,0},{0x13,0x03,0x21,0x41,0x01,0x20,0x40}};
        for(unsigned i=0;i<7 && forms[a[1]-1][i];i++) {
            unsigned f=forms[a[1]-1][i];char id[64];struct nt_text t={id,sizeof(id),0};tx_s(&t,"PCI\\");
            if(f&1) { tx_s(&t,"VEN_");tx_x(&t,vendor,4); }
            if(f&2) { tx_s(&t,"&DEV_");tx_x(&t,device,4); }
            if(f&4) { tx_s(&t,"&SUBSYS_");tx_x(&t,sub_id,4);tx_x(&t,sub_vendor,4); }
            if(f&0x60) { tx_s(&t,f&1?"&CC_":"CC_");tx_x(&t,base,2);tx_x(&t,sub,2);if(f&0x20) tx_x(&t,prog,2); }
            if(f&0x10) { tx_s(&t,"&REV_");tx_x(&t,revision,2); }
            bytes=wide_ascii(out,bytes,id,sizeof(out)-2);
        }
        out[bytes++]=0;out[bytes++]=0;break;
    }
    case 5:bytes=wide_ascii(out,0,"Net",sizeof(out));break;
    case 6:bytes=wide_ascii(out,0,net_guid,sizeof(out));break;
    case 7:case 10:case 11: {
        struct nt_text t={text,sizeof(text),0};
        if(a[1]==7) { tx_s(&t,net_guid);tx_s(&t,"\\0000"); }
        else if(a[1]==10) { tx_s(&t,"PCI bus ");tx_u(&t,s->pci_bus);tx_s(&t,", device ");tx_u(&t,s->pci_slot);
                            tx_s(&t,", function ");tx_u(&t,s->pci_function); }
        else { unsigned number=(unsigned)s->pci_bus*256u+s->pci_slot*8u+s->pci_function;tx_s(&t,"\\Device\\NTPNP_PCI");
               for(unsigned d=1000;d;d/=10) { char c[2]={(char)('0'+number/d%10),0};tx_s(&t,c); } }
        bytes=wide_ascii(out,0,text,sizeof(out));break;
    }
    case 12: {                                                         /* GUID_BUS_TYPE_PCI */
        static const uint8_t pci[16]={0xb0,0xdf,0xeb,0xc8,0x10,0xb5,0xd0,0x11,0x80,0xe5,0x00,0xa0,0xc9,0x25,0x42,0xe3};
        memcpy(out,pci,16);bytes=16;break;
    }
    case 13:pe_put32(out,5);bytes=4;break;                              /* PCIBus */
    case 14:pe_put32(out,s->pci_bus);bytes=4;break;
    case 15:bytes=wide_ascii(out,0,"PCI",sizeof(out));break;
    case 16:pe_put32(out,(uint32_t)s->pci_slot<<16|s->pci_function);bytes=4;break;
    case 18:pe_put32(out,0);bytes=4;break;                              /* InstallStateInstalled */
    case 19:pe_put32(out,1);bytes=4;break;                              /* CM_REMOVAL_POLICY_EXPECT_NO_REMOVAL */
    case 8:case 9:case 17:return 0xc0000034u;                           /* Manufacturer, FriendlyName, UINumber */
    default:return 0xc00000f0u;                                         /* STATUS_INVALID_PARAMETER_2 */
    }
    if(bytes>sizeof(out)) return fault(s,"nt-device-property-size");
    if(!wr(s,a[4],&bytes,4)) return fault(s,"nt-device-property-output");
    if(a[2]<bytes) return 0xc0000023u;                                  /* STATUS_BUFFER_TOO_SMALL */
    return wr(s,a[3],out,bytes)?0:fault(s,"nt-device-property-output");
}
uint64_t ndis_nt_service(struct ndis_nt_services *s,uint32_t op,uint32_t arguments)
{
    if(!s || !s->runtime || !ndis_host_live(s->runtime->host)) return NDIS_NT_CANCELLED;
    struct ndis_nt_runtime *r=s->runtime;uint32_t a[10]={0};
    /* A filler slot or a native veneer that never traps is no service. */
    if(op>=sizeof(specs)/sizeof(specs[0]) || !specs[op].name || (specs[op].code && !specs[op].patch) ||
       (specs[op].args && !rd(s,arguments,a,specs[op].args*4))) return fault(s,"nt-service-arguments");
    uint8_t old=0;
    switch(op) {
    case 0:case 1:return slist(s,a[0],a[1],op==1,true);
    case 2:return ndis_nt_free_mdl(r,a[0])?0:NDIS_NT_INVALID;
    case 4:return fault(s,"driver-bugcheck");
    case 5:return ndis_nt_lock_init(r,a[0])?0:NDIS_NT_INVALID;
    case 6:return 10000; /* actual PIT service: 1 ms in 100 ns units */
    case 7:return ndis_nt_lock(r,a[0],true,&old)?0:NDIS_NT_INVALID;
    case 8:return ndis_nt_unlock(r,a[0],true,0)?0:NDIS_NT_INVALID;
    case 9:
        if(a[4]) return fault(s,"nt-mdl-bugcheck-policy");
        return ndis_nt_map_mdl(r,a[0],a[1],a[2],a[3]);
    case 10:return ndis_nt_unicode_append(r,a[0],a[1],true);
    case 11:
        if(!a[1]) { struct ndis_nt_string empty;
            if(!rd(s,a[0],&empty,8)) return fault(s,"nt-unicode-null");
            empty.length=0;return wr(s,a[0],&empty,8)?0:fault(s,"nt-unicode-null"); }
        return ndis_nt_unicode_append(r,a[0],a[1],false);
    case 12:return ndis_nt_unicode_init(r,a[0],a[1])?0:NDIS_NT_INVALID;
    case 13:case 14:case 15: {
        unsigned width=op==13?1:op==14?4:2;
        return s->mmio && s->mmio(s->context,a[0],width,a[1])?0:fault(s,"nt-mmio-ownership");
    }
    case 16: {
        if(r->host->irql) return fault(s,"nt-file-irql");
        for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->handle[i].live && s->handle[i].value==a[0]) { s->handle[i].live=false;return 0; }
        for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->key[i].live && s->key[i].value==a[0]) { s->key[i].live=false;return 0; }
        int section=section_index(s,a[0]); /* views outlive their section handle */
        if(section>=0) { s->section[section].live=false;return 0; }
        return 0xc0000008u;
    }
    case 17: {
        if(r->host->irql) return fault(s,"nt-file-irql");
        uint32_t attrs[6];struct ndis_nt_string name;
        /* Only declared read-only support files; no root handle, arbitrary
         * device namespace, writes, delete-on-close or kernel handles. */
        if(!rd(s,a[2],attrs,24) || attrs[0]!=24 || attrs[1] || !rd(s,attrs[2],&name,8) ||
           (name.length&1) || name.length>name.maximum || name.length>512) return NDIS_NT_INVALID;
        uint32_t status=NDIS_NT_NOT_FOUND,handle=0,information=0;
        if(a[1]&~(0x80000000u|0x00120089u) || a[5]&~(0x20u|0x40u|0x4000u) || a[4]&~7u) status=0xc0000022u;
        else for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->file[i].present && s->file[i].bytes==name.length) {
            bool same=true;uint16_t left,right;
            for(unsigned j=0;j<name.length;j+=2) {
                if(!rd(s,name.buffer+j,&left,2)) { same=false;break; }
                right=s->file[i].name[j/2];
                if(attrs[3]&0x40) { if(left>='a' && left<='z') left-=32;if(right>='a' && right<='z') right-=32; }
                if(left!=right) { same=false;break; }
            }
            unsigned slot=0;while(slot<NDIS_NT_OBJECTS && s->handle[slot].live) slot++;
            bool sharing=true;
            for(unsigned j=0;j<NDIS_NT_OBJECTS;j++) if(s->handle[j].live && s->handle[j].file==i &&
                (!(a[4]&1) || !(s->handle[j].share&1))) sharing=false;
            if(same && !sharing) { status=0xc0000043u;break; }
            if(same && s->next_handle<UINT32_MAX && slot<NDIS_NT_OBJECTS) {
                handle=++s->next_handle;s->handle[slot].value=handle;s->handle[slot].file=i;s->handle[slot].live=true;
                s->handle[slot].share=a[4];s->handle[slot].access=a[1];
                status=0;information=1;break;
            }
            if(same) { status=0xc000009au;break; }
        }
        uint32_t iosb[2]={status,information};
        if(!wr(s,a[0],&handle,4) || !wr(s,a[3],iosb,8)) return fault(s,"nt-file-output");return status;
    }
    case 18:return divide(s,(uint64_t)a[0]|(uint64_t)a[1]<<32,(uint64_t)a[2]|(uint64_t)a[3]<<32);
    case 19:return ((uint64_t)a[0]|(uint64_t)a[1]<<32)*((uint64_t)a[2]|(uint64_t)a[3]<<32);
    case 20: {
        if(a[2]>4096 || a[0]>UINT32_MAX-a[2] || a[1]>UINT32_MAX-a[2]) return fault(s,"nt-strncpy-bounds");
        bool end=false;for(uint32_t i=0;i<a[2];i++) {
            uint8_t ch=0;if(!end && !rd(s,a[1]+i,&ch,1)) return fault(s,"nt-strncpy-source");
            if(!ch) end=true;if(!wr(s,a[0]+i,&ch,1)) return fault(s,"nt-strncpy-destination");
        }
        return a[0];
    }
    case 21:return r->host->irql;
    case 22:
        return s->stall && !s->stall(s->context,a[0])?0:fault(s,"nt-stall-unqualified");
    case 23:return ndis_nt_lock(r,a[0],false,&old)?old:NDIS_NT_INVALID;
    case 24:return ndis_nt_unlock(r,a[0],false,(uint8_t)a[1])?0:NDIS_NT_INVALID;
    case 31:return a[1]<=1 && ndis_nt_event_init(r,a[0],a[1]==0,(int32_t)a[2],1)?0:fault(s,"nt-event-init");
    case 32:case 33: {
        int32_t previous;
        if(op==32 && (a[2] || !ndis_nt_event_set(r,a[0],1,&previous))) return fault(s,"nt-event-set");
        if(op==33 && !ndis_nt_event_reset(r,a[0],&previous)) return fault(s,"nt-event-reset");
        return (uint32_t)previous;
    }
    case 34:case 35: {
        uint32_t objects[NDIS_NT_OBJECTS];unsigned count=op==34?1:a[0];
        uint32_t timeout=op==34?a[4]:a[6];int64_t due;
        if((op==34 && (a[2] || a[3])) || (op==35 && (a[2]>1 || a[4] || a[5])) ||
           !count || count>NDIS_NT_OBJECTS || (count>3 && !a[7]) ||
           (timeout && !rd(s,timeout,&due,8))) return fault(s,"nt-wait-arguments");
        if(op==34) objects[0]=a[0];
        else if(!rd(s,a[1],objects,count*4)) return fault(s,"nt-wait-objects");
        return ndis_nt_wait_begin(r,objects,count,op==35 && a[2]==0,timeout?&due:0,false);
    }
    case 36:return ndis_nt_event_init(r,a[0],false,(int32_t)a[1],(int32_t)a[2])?0:fault(s,"nt-semaphore-init");
    case 37: {
        int32_t previous;
        if(a[3] || !ndis_nt_event_set(r,a[0],(int32_t)a[2],&previous)) return fault(s,"nt-semaphore-release");
        return (uint32_t)previous;
    }
    case 38:
        return ndis_nt_raise(r,(uint8_t)a[0],&old)?old:NDIS_NT_INVALID;
    case 39:
        return ndis_nt_lower(r,(uint8_t)a[0])?0:NDIS_NT_INVALID;
    case 40: {
        bool equal;
        return ndis_nt_unicode_equal(r,a[0],a[1],(a[2]&255)!=0,&equal)?equal:fault(s,"nt-equal-unicode");
    }
    case 41:return ndis_nt_callback_create(r,a[0],a[1],(a[2]&255)!=0,(a[3]&255)!=0);
    case 42:return ndis_nt_callback_register(r,a[0],a[1],a[2]);
    case 43:return ndis_nt_callback_unregister(r,a[0])?0:NDIS_NT_INVALID;
    case 44:return ndis_nt_callback_notify(r,a[0],a[1],a[2]);
    case 45:case 46: {
        uint32_t count;int file=file_object_reference(s,a[0],op==45,&count); /* round 21: FILE_OBJECTs */
        if(file<0) return fault(s,"nt-file-object-count");
        if(file) return count;
        return ndis_nt_object_reference(r,a[0],op==45,&count)?count:NDIS_NT_INVALID;
    }
    case 47:return crt_strncmp(s,a[0],a[1],a[2]);
    case 48:return crt_wcslen(s,a[0]);
    case 49:return open_section(s,a);
    case 50:return map_section(s,a);
    case 51:return unmap_section(s,a);
    case 52:return power_information(s,a);
    case OP_ALLREM:case OP_AULLDIV:case OP_AULLREM:
        return arith64(s,op,(uint64_t)a[0]|(uint64_t)a[1]<<32,(uint64_t)a[2]|(uint64_t)a[3]<<32);
    case OP_POOL_ALLOCATE:return pool_allocate(s,a[0],a[1],a[2]);
    case OP_POOL_FREE:return ndis_nt_free(r,a[0])?0:NDIS_NT_INVALID;
    case OP_LOOKASIDE_INIT:return lookaside_init(s,a);
    case OP_LOOKASIDE_DELETE:return lookaside_step(s,a[0]);
    case OP_EX_SLIST_POP:return slist(s,a[0],0,false,false);
    case OP_EX_SLIST_PUSH:return slist(s,a[0],a[1],true,false);
    case OP_SYSTEM_TIME:return system_time(s,a[0]);
    case OP_TICK_COUNT:return tick_count(s,a[0]);
    case OP_RAISE_DPC:return ndis_nt_raise(r,2,&old)?old:NDIS_NT_INVALID;
    case OP_LOWER_IRQL:return ndis_nt_lower(r,(uint8_t)a[0])?0:NDIS_NT_INVALID;
    case OP_PERFORMANCE_COUNTER: {
        /* The monotonic 100 ns clock; its frequency is 10 MHz. */
        uint32_t frequency[2]={10000000u,0};
        if(a[0] && !wr(s,a[0],frequency,8)) return fault(s,"nt-performance-counter");
        return r->ops.now(r->ops.context);
    }
    case OP_STRRCHR:return crt_strrchr(s,a[0],a[1]);
    case OP_STRSTR:return crt_search(s,a[0],a[1],1);
    case OP_WCSCPY:return crt_wcscpy(s,a[0],a[1]);
    case OP_WCSSTR:return crt_search(s,a[0],a[1],2);
    case OP_ATOI:return crt_atoi(s,a[0]);
    case OP_STRNCAT:return crt_strncat(s,a[0],a[1],a[2]);
    case OP_WCSUPR:return crt_wcsupr(s,a[0]);
    case OP_SPRINTF:return crt_printf(s,a[0],false,0,a[1],arguments+8);
    case OP_SNPRINTF:return crt_printf(s,a[0],true,a[1],a[2],arguments+12);
    case OP_VSNPRINTF:return crt_printf(s,a[0],true,a[1],a[2],a[3]);
    case OP_DBGPRINT:return debug_print(s,a[0],arguments+4);
    case OP_INIT_ANSI:return ndis_nt_ansi_init(r,a[0],a[1])?0:NDIS_NT_INVALID;
    case OP_ANSI_TO_UNICODE:case OP_UNICODE_TO_ANSI: {
        bool ok;uint32_t status=op==OP_ANSI_TO_UNICODE?ndis_nt_ansi_to_unicode(r,a[0],a[1],(a[2]&255)!=0,&ok):
            ndis_nt_unicode_to_ansi(r,a[0],a[1],(a[2]&255)!=0,&ok);
        return ok?status:NDIS_NT_INVALID;
    }
    case OP_FREE_UNICODE:return ndis_nt_unicode_free(r,a[0])?0:NDIS_NT_INVALID;
    case OP_UNICODE_TO_INTEGER:return unicode_to_integer(s,a[0],a[1],a[2]);
    case OP_READ_PORT_BUFFER_UCHAR:case OP_READ_PORT_BUFFER_USHORT:case OP_READ_PORT_BUFFER_ULONG:
    case OP_WRITE_PORT_BUFFER_UCHAR:case OP_WRITE_PORT_BUFFER_USHORT:case OP_WRITE_PORT_BUFFER_ULONG: {
        unsigned k=(op-OP_READ_PORT_BUFFER_UCHAR)%3u;
        return port_buffer(s,k==0?1:k==1?2:4,op>=OP_WRITE_PORT_BUFFER_UCHAR,a[0],a[1],a[2]);
    }
    case OP_MAP_IO_SPACE:return map_io_space(s,a);
    case OP_UNMAP_IO_SPACE:return unmap_io_space(s,a);
    case OP_IO_BUILD_SYNCHRONOUS:return io_build_synchronous(s,a);
    case OP_ZW_OPEN_KEY:return zw_open_key(s,a);
    case OP_ZW_QUERY_VALUE_KEY:return zw_query_value_key(s,a);
    /* fx-ndis round 20. IoWMIRegistrationControl (WMIREG_ACTION_REGISTER 1
     * to BLOCK_IRPS 5, optionally WMIREG_FLAG_CALLBACK): STATUS_SUCCESS, as
     * ReactOS 0.4.15 ntoskrnl/wmi/wmi.c returns it; CiukiOS has no WMI
     * service, so no consumer will query or enable the provider (Windows'
     * state without a consumer). WmiQueryTraceInformation and
     * WmiTraceMessage: no trace logger exists, so the logger handle names
     * none: STATUS_INVALID_HANDLE (Microsoft WmiTraceMessage). */
    case OP_WMI_REGISTRATION:
        if((a[1]&~0x80000000u)<1 || (a[1]&~0x80000000u)>5) return 0xc000000du; /* STATUS_INVALID_PARAMETER */
        return 0;
    case OP_WMI_QUERY_TRACE:
        if(a[3] && !wr(s,a[3],&(uint32_t){0},4)) return fault(s,"nt-wmi-output");
        return 0xc0000008u;
    case OP_WMI_TRACE_MESSAGE:return 0xc0000008u;
    /* IoReleaseCancelSpinLock(Irql): releases the cancel spin lock the I/O
     * manager holds while it calls a cancel routine and restores Irql.
     * Releasing a lock nobody holds corrupts it on Windows: a contained fault. */
    case OP_RELEASE_CANCEL_LOCK:
        if(!s->cancel_lock) return fault(s,"nt-cancel-lock-not-held");
        s->cancel_lock=false;return ndis_nt_lower(r,(uint8_t)a[0])?0:NDIS_NT_INVALID;
    case OP_KE_CLEAR_EVENT: {
        int32_t previous;return ndis_nt_event_reset(r,a[0],&previous)?0:fault(s,"nt-event-clear");
    }
    case OP_IO_ALLOCATE_IRP:return io_allocate_irp(s,a);
    case OP_IO_FREE_IRP:return io_free_irp(s,a[0]);
    case OP_IO_CANCEL_IRP:return io_cancel_irp(s,a[0]);
    case OP_IO_BUILD_IOCTL:return io_build_ioctl(s,a);
    case OP_IO_RELATED_DEVICE:return io_related_device(s,a[0]);
    case OP_OB_REFERENCE_BY_HANDLE:return ob_reference_by_handle(s,a);
    case OP_IO_REGISTER_PNP:return io_register_pnp(s,a);
    case OP_IO_UNREGISTER_PNP:return io_unregister_pnp(s,a[0]);
    case OP_IO_DEVICE_PROPERTY:return io_device_property(s,a);
    case OP_IO_ALLOCATE_ERROR_LOG:return io_allocate_error_log(s,a);
    case OP_IO_WRITE_ERROR_LOG:return io_write_error_log(s,a[0]);
    case OP_KE_INITIALIZE_DPC:return ke_initialize_dpc(s,a);
    case OP_KE_INSERT_DPC:return ndis_nt_dpc_insert(r,a[0],a[1],a[2])?1:0;
    case OP_KE_REMOVE_DPC:return ndis_nt_dpc_remove(r,a[0])?1:0;
    case OP_KE_INITIALIZE_TIMER:return ke_initialize_timer(s,a[0],0);
    case OP_KE_INITIALIZE_TIMER_EX:return ke_initialize_timer(s,a[0],a[1]);
    case OP_KE_SET_TIMER:return ke_set_timer(s,a[0],a[1],a[2],0,a[3]);
    case OP_KE_SET_TIMER_EX:return ke_set_timer(s,a[0],a[1],a[2],a[3],a[4]);
    case OP_KE_CANCEL_TIMER: {
        bool previous=false;
        return ndis_nt_timer_cancel(r,a[0],&previous)?previous:fault(s,"nt-timer-cancel");
    }
    case OP_ACQUIRE_CANCEL_LOCK:
        /* The I/O manager's cancel lock (ReactOS IoAcquireCancelSpinLock):
         * DISPATCH_LEVEL, the previous IRQL returned; acquiring it twice
         * would spin forever on a uniprocessor. */
        if(s->cancel_lock || !ndis_nt_raise(r,2,&old)) return fault(s,"nt-cancel-lock-held");
        if(!wr(s,a[0],&old,1)) { (void)ndis_nt_lower(r,old);return fault(s,"nt-cancel-lock-irql"); }
        s->cancel_lock=true;return 0;
    case OP_REMOVE_LOCK_INIT:case OP_REMOVE_LOCK_ACQUIRE:case OP_REMOVE_LOCK_RELEASE:case OP_REMOVE_LOCK_RELEASE_WAIT:
        return remove_lock(s,op,a);
    case OP_IRP_CALL:case OP_IRP_COMPLETE:return irp_loop(s,a,arguments);
    /* KeQueryInterruptTime: 100 ns units since boot, the same monotonic
     * clock as KeQueryPerformanceCounter (newer NVNRM.SYS). */
    case OP_KE_QUERY_INTERRUPT_TIME:return r->ops.now(r->ops.context);
    case OP_CONTIGUOUS_ALLOCATE:return contiguous_allocate(s,a);
    case OP_CONTIGUOUS_FREE:return contiguous_free(s,a);
    case OP_PHYSICAL_ADDRESS: {
        uint32_t physical=0;
        return ndis_nt_pool_physical(r,a[0],1,&physical,NULL)?physical:0;
    }
    case 25:case 26:case 27:case 28:case 29:case 30: {
        unsigned width=(op==25 || op==28)?1:(op==26 || op==29)?4:2;bool ok=false;
        uint32_t result=s->port?s->port(s->context,a[0],width,op>=28,a[1],&ok):0;
        return ok?result:fault(s,"nt-port-ownership");
    }
    default:return fault(s,"nt-service-arguments");
    }
}

int ndis_nt_irp_register(struct ndis_nt_services *s,uint32_t address,uint32_t status_address,
                         uint32_t maximum,void *ctx,void (*complete)(void *,int32_t,uint32_t))
{
    uint32_t status[2];
    if(!s || !s->runtime || !ndis_host_live(s->runtime->host) || !complete || !address ||
       !rd(s,status_address,status,8)) return 0;
    unsigned slot=NDIS_NT_OBJECTS;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) {
        if(s->irp[i].live && s->irp[i].address==address) return 0;
        if(!s->irp[i].live && slot==NDIS_NT_OBJECTS) slot=i;
    }
    if(slot==NDIS_NT_OBJECTS) return 0;
    s->irp[slot]=(struct ndis_nt_irp){address,status_address,s->runtime->host->generation,maximum,ctx,complete,true};return 1;
}
void ndis_nt_services_stop(struct ndis_nt_services *s)
{
    if(!s) return;
    for(unsigned i=0;i<NDIS_NT_SECTIONS;i++) s->section[i].live=false;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) s->built[i].live=s->key[i].live=false; /* pool records, freed with the pool */
    for(unsigned i=0;i<NDIS_NT_COMPLETING;i++) s->completing[i].live=false;
    /* Views stay borrowed in the retained address space until it is
     * destroyed; nothing is freed through them, and a pool view keeps its
     * run's reference (the run is retained with the host). */
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) {
        s->handle[i].live=false;
        if(s->irp[i].live) {
            s->irp[i].live=false;
            s->irp[i].complete(s->irp[i].context,(int32_t)NDIS_NT_CANCELLED,0);
        }
    }
}
