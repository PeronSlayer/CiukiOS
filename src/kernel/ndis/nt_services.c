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
#include "config_store.h"
#include "isa_cm.h"
/* code: a native user veneer (no trap) of code_bytes; a native body longer
 * than one 32-byte slot spans the following filler entries (name NULL).
 * patch: offset+1 of the byte receiving the entry's own operation number
 * when the native body traps back to the kernel (0: none). */
struct spec {
    const char *module,*name; enum ndis_abi abi; uint16_t bytes; unsigned args;
    const uint8_t *code; uint8_t code_bytes,patch;
    /* fx-ndis round 26: offset+1 of a CALL rel32 to IofCompleteRequest's
     * veneer (0: none), resolved at emission. */
    uint8_t call;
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
/* fx-ndis round 23: the callback loop every native that calls back into the
 * driver uses (round 22's IRP loop generalised). Entry: the 44-byte frame
 * holds the phase and the two fastcall argument registers; the kernel step
 * (EBX the entry's operation, ECX the frame) returns the result in EAX with
 * EDX 0, or EDX n (1-6) with a stdcall call written into the frame: word 2
 * the identity of the pending call, word 3 the routine, words 4.. its n
 * arguments. The veneer pushes them, calls the routine in the driver's
 * context, restores ESP from EBP (a routine of another arity cannot unbalance
 * the frame) and reports its EAX as phase 1 until EDX is 0. A stdcall entry's
 * own arguments lie at frame+56 (frame, saved EBP and EBX, return address).
 * The operation number is a 32-bit immediate (byte 23 patched). IofCallDriver
 * is phase 0 and IofCompleteRequest phase 2 (ReactOS 0.4.15
 * ntoskrnl/io/iomgr/irp.c); the round 23 entries start at phase 0.
 * NASM 2.16 listing in docs/design/ndis-user-host.md "Round 23". */
#define NATIVE_LOOP_BODY(phase) \
    0x53,0x55,0x83,0xec,0x2c,0xc7,0x04,0x24,phase,0x00,0x00,0x00,                     /* push ebx;push ebp;sub esp,44;mov dword [esp],phase */ \
    0x89,0x4c,0x24,0x04,0x89,0x54,0x24,0x08,                                          /* mov [esp+4],ecx;mov [esp+8],edx */ \
    0x89,0xe1,0xbb,0x00,0x00,0x00,0x00,0xb8,0x09,0x00,0x44,0x4e,0xcd,0x80,            /* l: mov ecx,esp;mov ebx,op;mov eax,NDIS_USER_NT;int 80h */ \
    0x85,0xd2,0x74,0x1c,0x89,0xe5,0x89,0xd1,                                          /* test edx,edx;jz d;mov ebp,esp;mov ecx,edx */ \
    0xff,0x74,0x8d,0x0c,0xe2,0xfa,0xff,0x55,0x0c,0x89,0xec,                           /* p: push dword [ebp+ecx*4+12];loop p;call [ebp+12];mov esp,ebp */ \
    0x89,0x44,0x24,0x04,0xc7,0x04,0x24,0x01,0x00,0x00,0x00,0xeb,0xd2,                /* mov [esp+4],eax;mov dword [esp],1;jmp l */ \
    0x83,0xc4,0x2c,0x5d,0x5b                                                          /* d: add esp,44;pop ebp;pop ebx */
static const uint8_t native_call_driver[]={NATIVE_LOOP_BODY(0x00),0xc3};
static const uint8_t native_complete_request[]={NATIVE_LOOP_BODY(0x02),0xc3};
/* Round 23 stdcall loops: DMA_OPERATIONS AllocateAdapterChannel (20 bytes)
 * and GetScatterGatherList (32), RtlQueryRegistryValues (20). */
static const uint8_t native_loop_20[]={NATIVE_LOOP_BODY(0x00),0xc2,0x14,0x00};
static const uint8_t native_loop_32[]={NATIVE_LOOP_BODY(0x00),0xc2,0x20,0x00};
/* PoCallDriver (8 bytes) and PoRequestPowerIrp (24). */
static const uint8_t native_loop_4[]={NATIVE_LOOP_BODY(0x00),0xc2,0x04,0x00};
static const uint8_t native_loop_8[]={NATIVE_LOOP_BODY(0x00),0xc2,0x08,0x00};
static const uint8_t native_loop_24[]={NATIVE_LOOP_BODY(0x00),0xc2,0x18,0x00};
/* _except_handler3 (the MSVC SEH frame handler). Round 24 (lead decision
 * 3): the kernel dispatches exceptions to the driver's frames and performs
 * _except_handler3's work itself (seh.c), recognising the frames by this
 * entry's address; called directly it declines (ExceptionContinueSearch).
 * At +6 (NDIS_SEH_STUB) the return stub of the routines the dispatch runs:
 * their EAX to operation 0x5345 (NDIS_SEH_OPERATION, outside the export
 * slots), which never returns here.
 * NASM listing in docs/design/ndis-user-host.md "Round 24". */
static const uint8_t native_continue_search[]={0xb8,0x01,0x00,0x00,0x00,0xc3,  /* mov eax,1;ret */
    0x89,0xc1,0xbb,0x45,0x53,0x00,0x00,0xb8,0x09,0x00,0x44,0x4e,0xcd,0x80,0x0f,0x0b}; /* mov ecx,eax;mov ebx,5345h;mov eax,NDIS_USER_NT;int 80h;ud2 */
/* fx-ndis round 26 (lead decision 1): IopInvalidDeviceRequest (ReactOS
 * 0.4.15 ntoskrnl/io/iomgr/driver.c), the routine IopInitializeDriverModule
 * stores in every MajorFunction entry before DriverEntry: IoStatus.Status
 * STATUS_INVALID_DEVICE_REQUEST, Information 0, IofCompleteRequest(Irp,
 * IO_NO_INCREMENT), return STATUS_INVALID_DEVICE_REQUEST. Exported as
 * CiukiInvalidDeviceRequest (no Windows export of that name exists; the
 * address is what drivers see in MajorFunction). The CALL's rel32 (bytes
 * 20-23) targets IofCompleteRequest's veneer (operation 146).
 * NASM 2.16 listing in docs/design/ndis-user-host.md "Round 26". */
static const uint8_t native_invalid_request[]={
    0x8b,0x44,0x24,0x08,0xc7,0x40,0x18,0x10,0x00,0x00,0xc0,                         /* mov eax,[esp+8];mov dword [eax+18h],0C0000010h */
    0x83,0x60,0x1c,0x00,0x89,0xc1,0x31,0xd2,                                          /* and dword [eax+1Ch],0;mov ecx,eax;xor edx,edx */
    0xe8,0x00,0x00,0x00,0x00,0xb8,0x10,0x00,0x00,0xc0,0xc2,0x08,0x00};               /* call IofCompleteRequest;mov eax,0C0000010h;ret 8 */
#define NATIVE_CALL_COMPLETE 21
#undef NATIVE_LOOP_BODY
#define NATIVE_LOOP_PATCH 24
#define NATIVE_LOOP_FRAME 44u
#define NATIVE_LOOP_STACK (NATIVE_LOOP_FRAME+12u)
#define N(n,a,b,c) {"NTOSKRNL.EXE",n,a,b,c,0,0,0,0}
#define H(n,a,b,c) {"HAL.DLL",n,a,b,c,0,0,0,0}
#define NATIVE(m,n,a,b,c,code,patch) {m,n,a,b,c,code,sizeof(code),patch,0}
#define NATIVE_CALLING(m,n,a,b,c,code,call) {m,n,a,b,c,code,sizeof(code),0,call}
#define FILLER {0,0,NDIS_ABI_STDCALL,0,0,0,0,0,0}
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
    FILLER, /* round 23: IoCancelIrp moved to its callback loop (operation 195) */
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
    NATIVE("NTOSKRNL.EXE","IofCallDriver",NDIS_ABI_FASTCALL,0,3,native_call_driver,NATIVE_LOOP_PATCH), FILLER, FILLER,
    NATIVE("NTOSKRNL.EXE","IofCompleteRequest",NDIS_ABI_FASTCALL,0,3,native_complete_request,NATIVE_LOOP_PATCH), FILLER, FILLER,
    N("KeQueryInterruptTime",NDIS_ABI_STDCALL,0,0),
    NATIVE("NTOSKRNL.EXE","InterlockedCompareExchange",NDIS_ABI_FASTCALL,4,0,native_compare_exchange,0),
    /* fx-ndis round 23 (operations 151-174): NVNRM.SYS's interrupt object,
     * DMA adapter (IoGetDmaAdapter and its DMA_OPERATIONS table: the HAL.DLL
     * routines of the same signature, Ciuki* entries for the members HAL.DLL
     * does not export) and its service-key writes. */
    N("IoConnectInterrupt",NDIS_ABI_STDCALL,44,11),
    N("IoDisconnectInterrupt",NDIS_ABI_STDCALL,4,1),
    N("IoGetDmaAdapter",NDIS_ABI_STDCALL,12,3),
    N("CiukiPutDmaAdapter",NDIS_ABI_STDCALL,4,1),
    H("HalAllocateCommonBuffer",NDIS_ABI_STDCALL,16,4),
    H("HalFreeCommonBuffer",NDIS_ABI_STDCALL,24,6),
    NATIVE("NTOSKRNL.EXE","CiukiAllocateAdapterChannel",NDIS_ABI_STDCALL,20,3,native_loop_20,NATIVE_LOOP_PATCH), FILLER, FILLER,
    H("IoFlushAdapterBuffers",NDIS_ABI_STDCALL,24,6),
    H("IoFreeAdapterChannel",NDIS_ABI_STDCALL,4,1),
    H("IoFreeMapRegisters",NDIS_ABI_STDCALL,12,3),
    H("IoMapTransfer",NDIS_ABI_STDCALL,24,6),
    N("CiukiGetDmaAlignment",NDIS_ABI_STDCALL,4,1),
    H("HalReadDmaCounter",NDIS_ABI_STDCALL,4,1),
    NATIVE("NTOSKRNL.EXE","CiukiGetScatterGatherList",NDIS_ABI_STDCALL,32,3,native_loop_32,NATIVE_LOOP_PATCH), FILLER, FILLER,
    N("CiukiPutScatterGatherList",NDIS_ABI_STDCALL,12,3),
    N("ZwCreateKey",NDIS_ABI_STDCALL,28,7),
    N("ZwSetValueKey",NDIS_ABI_STDCALL,24,6),
    NATIVE("NTOSKRNL.EXE","RtlQueryRegistryValues",NDIS_ABI_STDCALL,20,3,native_loop_20,NATIVE_LOOP_PATCH), FILLER, FILLER,
    /* fx-ndis round 23 (operations 175-194): nvnetbus.sys's device objects,
     * device stacks, device interfaces, power IRPs, MDL locking, swprintf and
     * the SEH frame handler. */
    N("IoCreateDevice",NDIS_ABI_STDCALL,28,7),
    N("IoDeleteDevice",NDIS_ABI_STDCALL,4,1),
    N("IoAttachDeviceToDeviceStack",NDIS_ABI_STDCALL,8,2),
    N("IoDetachDevice",NDIS_ABI_STDCALL,4,1),
    N("IoGetAttachedDeviceReference",NDIS_ABI_STDCALL,4,1),
    N("IoRegisterDeviceInterface",NDIS_ABI_STDCALL,16,4),
    N("IoSetDeviceInterfaceState",NDIS_ABI_STDCALL,8,2),
    N("IoInvalidateDeviceRelations",NDIS_ABI_STDCALL,8,2),
    NATIVE("NTOSKRNL.EXE","PoCallDriver",NDIS_ABI_STDCALL,8,3,native_loop_8,NATIVE_LOOP_PATCH), FILLER, FILLER,
    N("PoStartNextPowerIrp",NDIS_ABI_STDCALL,4,1),
    N("PoSetPowerState",NDIS_ABI_STDCALL,12,3),
    NATIVE("NTOSKRNL.EXE","PoRequestPowerIrp",NDIS_ABI_STDCALL,24,3,native_loop_24,NATIVE_LOOP_PATCH), FILLER, FILLER,
    N("MmProbeAndLockPages",NDIS_ABI_STDCALL,12,3),
    N("MmUnlockPages",NDIS_ABI_STDCALL,4,1),
    N("swprintf",NDIS_ABI_CDECL,0,2),
    NATIVE("NTOSKRNL.EXE","_except_handler3",NDIS_ABI_CDECL,0,0,native_continue_search,0),
    /* Round 23 (operation 195): IoCancelIrp calls the driver's cancel routine. */
    NATIVE("NTOSKRNL.EXE","IoCancelIrp",NDIS_ABI_STDCALL,4,3,native_loop_4,NATIVE_LOOP_PATCH), FILLER, FILLER,
    /* Round 26 (operation 198): the I/O manager's IopInvalidDeviceRequest. */
    NATIVE_CALLING("NTOSKRNL.EXE","CiukiInvalidDeviceRequest",NDIS_ABI_STDCALL,8,2,native_invalid_request,NATIVE_CALL_COMPLETE)
};
#undef N
#undef H
#undef NATIVE
#undef NATIVE_CALLING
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
    OP_IRP_COMPLETE_FILLER1, OP_IRP_COMPLETE_FILLER2, OP_KE_QUERY_INTERRUPT_TIME, OP_INTERLOCKED_COMPARE_EXCHANGE,
    OP_CONNECT_INTERRUPT, OP_DISCONNECT_INTERRUPT, OP_GET_DMA_ADAPTER, OP_PUT_DMA_ADAPTER, OP_ALLOCATE_COMMON_BUFFER,
    OP_FREE_COMMON_BUFFER, OP_ALLOCATE_ADAPTER_CHANNEL, OP_ALLOCATE_ADAPTER_CHANNEL_FILLER1, OP_ALLOCATE_ADAPTER_CHANNEL_FILLER2,
    OP_FLUSH_ADAPTER_BUFFERS, OP_FREE_ADAPTER_CHANNEL, OP_FREE_MAP_REGISTERS, OP_MAP_TRANSFER, OP_GET_DMA_ALIGNMENT,
    OP_READ_DMA_COUNTER, OP_GET_SCATTER_GATHER, OP_GET_SCATTER_GATHER_FILLER1, OP_GET_SCATTER_GATHER_FILLER2,
    OP_PUT_SCATTER_GATHER, OP_ZW_CREATE_KEY, OP_ZW_SET_VALUE_KEY, OP_QUERY_REGISTRY, OP_QUERY_REGISTRY_FILLER1,
    OP_QUERY_REGISTRY_FILLER2,
    OP_CREATE_DEVICE, OP_DELETE_DEVICE, OP_ATTACH_DEVICE, OP_DETACH_DEVICE, OP_ATTACHED_REFERENCE,
    OP_REGISTER_INTERFACE, OP_INTERFACE_STATE, OP_INVALIDATE_RELATIONS, OP_PO_CALL_DRIVER, OP_PO_CALL_DRIVER_FILLER1,
    OP_PO_CALL_DRIVER_FILLER2, OP_PO_START_NEXT, OP_PO_SET_STATE, OP_PO_REQUEST, OP_PO_REQUEST_FILLER1, OP_PO_REQUEST_FILLER2,
    OP_PROBE_AND_LOCK, OP_UNLOCK_PAGES, OP_SWPRINTF, OP_EXCEPT_HANDLER3, OP_IO_CANCEL_LOOP, OP_IO_CANCEL_LOOP_FILLER1,
    OP_IO_CANCEL_LOOP_FILLER2, OP_INVALID_REQUEST, OP_COUNT
};
_Static_assert(OP_COUNT==sizeof(specs)/sizeof(specs[0]),"round 19-20 operation numbers follow the spec table");
_Static_assert(OP_IO_BUILD_SYNCHRONOUS==100,"round 20 operations are appended");
_Static_assert(OP_KE_CLEAR_EVENT==111,"round 21 operations are appended");
_Static_assert(OP_KE_INITIALIZE_DPC==123 && OP_IRP_CALL==143 && OP_IRP_COMPLETE==146,"round 22 operations are appended");
_Static_assert(OP_CONNECT_INTERRUPT==151 && OP_QUERY_REGISTRY==172 && OP_CREATE_DEVICE==175 && OP_PO_CALL_DRIVER==183 &&
               OP_PO_REQUEST==188 && OP_IO_CANCEL_LOOP==195,"round 23 operations are appended");
_Static_assert(OP_INVALID_REQUEST==198 && OP_COUNT==199,"round 26 operation is appended");
_Static_assert(NDIS_NT_EXPORTS==OP_COUNT+2,"one slot per spec entry plus KeTickCount and IoFileObjectType");
/* fx-ndis round 24: the veneer of _except_handler3 at a veneer base, and
 * whether an operation is a callback loop's (its veneer asks the kernel
 * for driver calls on the caller's stack: seh.c keeps unwinding below it). */
uint32_t ndis_nt_seh_handler(uint32_t base)
{
    for(unsigned i=0;i<sizeof(specs)/sizeof(specs[0]);i++)
        if(specs[i].name && !strncmp(specs[i].name,"_except_handler3",17)) return base+i*32u;
    return 0;
}
bool ndis_nt_loop_operation(uint32_t operation)
{ return operation<sizeof(specs)/sizeof(specs[0]) && specs[operation].code && specs[operation].patch==NATIVE_LOOP_PATCH; }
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
            if(s->call) {                          /* round 26: CALL rel32 to IofCompleteRequest's veneer */
                if(s->call<2 || s->call+3u>s->code_bytes || s->code[s->call-2]!=0xe8) return 0;
                pe_put32(p+s->call-1,(uint32_t)(OP_IRP_COMPLETE*32u)-(i*32u+s->call+3u));
            }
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
    /* fx-ndis round 23: swprintf writes UTF-16 units and reads a UTF-16
     * format (unit 2); the others bytes (unit 1). */
    bool wide;unsigned unit;
    char *text;uint32_t text_capacity;
    uint8_t buffer[64];unsigned fill;
};
static void crt_flush(struct crt_out *o)
{
    if(o->text || !o->fill || o->failed) { o->fill=0;return; }
    if(o->at>UINT32_MAX-o->written || !wr(o->s,o->at+o->written,o->buffer,o->fill)) o->failed=true;
    o->written+=o->fill;o->fill=0;
}
static void crt_emit_unit(struct crt_out *o,uint16_t u)
{
    if(o->bounded && o->count>=o->limit) { o->count++;o->cut=true;return; }
    if(o->text) { if(o->count+1<o->text_capacity) o->text[o->count]=(char)u;else o->cut=true; }
    else if(o->wide) {
        if(o->fill+2>sizeof(o->buffer)) crt_flush(o);
        o->buffer[o->fill++]=(uint8_t)u;o->buffer[o->fill++]=(uint8_t)(u>>8);
        if(o->fill==sizeof(o->buffer)) crt_flush(o);
    } else { o->buffer[o->fill++]=(uint8_t)u;if(o->fill==sizeof(o->buffer)) crt_flush(o); }
    o->count++;
}
/* A character of the system code page; in wide output its UTF-16 unit. */
static void crt_emit(struct crt_out *o,uint8_t c)
{
    if(!o->wide) { crt_emit_unit(o,c);return; }
    uint16_t u=c;size_t produced,required;
    if(c>=0x80 && ciuki_ansi_to_utf16(ciuki_system_ansi_page(),&c,1,&u,2,&produced,&required)!=CIUKI_ANSI_OK) u='?';
    crt_emit_unit(o,u);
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
        if(wide && o->wide) crt_emit_unit(o,(uint16_t)c);
        else crt_emit(o,(uint8_t)(wide?crt_char_of(c):(int)c));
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
        uint32_t c;if(!crt_unit(o->s,format,i++,o->unit,&c)) return 0;
        if(!c) return 1;
        if(o->failed) return 0;
        if(o->cut) return 1;
        if(c!='%') { if(o->wide) crt_emit_unit(o,(uint16_t)c);else crt_emit(o,(uint8_t)c);continue; }
        unsigned flags=0;int32_t width=0,precision=-1;
        for(;;) {
            if(!crt_unit(o->s,format,i,o->unit,&c)) return 0;
            unsigned f=c=='-'?CRT_LEFT:c=='+'?CRT_PLUS:c==' '?CRT_SPACE:c=='#'?CRT_ALT:c=='0'?CRT_ZERO:0;
            if(!f) break;
            flags|=f;i++;
        }
        if(c=='*') {
            uint32_t v;if(!crt_arg(o,ap,&v)) return 0;
            width=(int32_t)v;if(width<0) { flags|=CRT_LEFT;width=width==INT32_MIN?INT32_MAX:-width; }
            i++;if(!crt_unit(o->s,format,i,o->unit,&c)) return 0;
        } else while(c>='0' && c<='9') {
            width=width>(INT32_MAX-9)/10?INT32_MAX:width*10+(int32_t)(c-'0');
            i++;if(!crt_unit(o->s,format,i,o->unit,&c)) return 0;
        }
        if(c=='.') {
            precision=0;i++;if(!crt_unit(o->s,format,i,o->unit,&c)) return 0;
            if(c=='*') {
                uint32_t v;if(!crt_arg(o,ap,&v)) return 0;
                precision=(int32_t)v<0?-1:(int32_t)v;
                i++;if(!crt_unit(o->s,format,i,o->unit,&c)) return 0;
            } else while(c>='0' && c<='9') {
                precision=precision>(INT32_MAX-9)/10?INT32_MAX:precision*10+(int32_t)(c-'0');
                i++;if(!crt_unit(o->s,format,i,o->unit,&c)) return 0;
            }
        }
        bool wide64=false,half=false,longer=false;
        for(;;) {
            uint32_t d=0,e=0;
            if(c=='h') { half=true;i++; }
            else if(c=='l' || c=='w') {
                if(c=='l' && crt_unit(o->s,format,i+1,o->unit,&d) && d=='l') { wide64=true;i+=2; }
                else { longer=true;i++; }
            } else if(c=='L') { longer=true;i++; }
            else if(c=='I') {
                if(crt_unit(o->s,format,i+1,o->unit,&d) && crt_unit(o->s,format,i+2,o->unit,&e) && d=='6' && e=='4') { wide64=true;i+=3; }
                else if(d=='3' && e=='2') i+=3;
                else i++; /* I: pointer sized, 32 bits on x86 */
            } else break;
            if(!crt_unit(o->s,format,i,o->unit,&c)) return 0;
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
            /* Microsoft: in the wide functions %c/%s are wide and %C/%S narrow. */
            bool wide=((c=='C')!=o->wide)?!half:longer;
            if(!(flags&CRT_LEFT)) crt_pad(o,' ',width-1);
            if(wide && o->wide) crt_emit_unit(o,(uint16_t)v);
            else crt_emit(o,(uint8_t)(wide?crt_char_of(v&0xffffu):(int)(v&255u)));
            if(flags&CRT_LEFT) crt_pad(o,' ',width-1);
            break;
        }
        case 's':case 'S': {
            uint32_t v;if(!crt_arg(o,ap,&v)) return 0;
            bool wide=((c=='S')!=o->wide)?!half:longer;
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
        default:if(o->wide) crt_emit_unit(o,(uint16_t)c);else crt_emit(o,(uint8_t)c);break;
        }
    }
}
/* sprintf(buffer, format, ...): the whole output and a NUL. _snprintf and
 * _vsnprintf(buffer, count, format, ...|va_list): at most count characters;
 * a NUL only when the output is shorter than count; -1 when it was cut. */
static uint64_t crt_printf_as(struct ndis_nt_services *s,uint32_t buffer,bool bounded,uint32_t count,uint32_t format,uint32_t args,bool wide)
{
    struct crt_out o={.s=s,.at=buffer,.limit=count,.bounded=bounded,.wide=wide,.unit=wide?2u:1u};struct crt_args ap={args};
    if(!crt_format(&o,format,&ap)) return ndis_host_live(s->runtime->host)?fault(s,"nt-printf-arguments"):NDIS_NT_CANCELLED;
    uint32_t total=o.count;
    if(!bounded || total<count) crt_emit(&o,0);
    crt_flush(&o);
    if(o.failed) return fault(s,"nt-printf-output");
    return bounded && total>count?UINT32_MAX:total;
}
static uint64_t crt_printf(struct ndis_nt_services *s,uint32_t buffer,bool bounded,uint32_t count,uint32_t format,uint32_t args)
{ return crt_printf_as(s,buffer,bounded,count,format,args,false); }
/* DbgPrint: the formatted text in the kernel log (one bounded line per call,
 * at most NDIS_NT_DEBUG_LINES per host lifetime); STATUS_SUCCESS. */
static uint64_t debug_print(struct ndis_nt_services *s,uint32_t format,uint32_t args)
{
    char text[NDIS_NT_DEBUG_TEXT];
    struct crt_out o={.s=s,.text=text,.text_capacity=sizeof(text),.unit=1};struct crt_args ap={args};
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
    /* Round 23: the whole record (a slot an IoFreeIrp released kept "allocated"). */
    s->built[slot]=(__typeof__(s->built[0])){.address=irp,.event=a[5],.iosb=a[6],.live=true};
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
/* fx-ndis round 32 (agent H, teams): a team member's own PCI PDO (-1: the
 * host's PDO or none), and the configuration space of the function a PDO
 * stands for (member -1: the host's first adapter). */
static int member_pdo_of(const struct ndis_nt_services *s,uint32_t device)
{
    if(!device) return -1;
    for(unsigned i=0;i<NDIS_NT_MEMBER_PDOS;i++) if(s->member_pdo[i].live && s->member_pdo[i].pdo==device) return (int)i;
    return -1;
}
static unsigned pdo_pci(struct ndis_nt_services *s,int member,bool write,unsigned offset,void *data,unsigned bytes)
{
    if(member<0) return s->pci?s->pci(s->context,write,offset,data,bytes):0;
    return s->member_pci?s->member_pci(s->context,s->member_pdo[member].index,write,offset,data,bytes):0;
}
int ndis_nt_member_pdo(struct ndis_nt_services *s,uint32_t pdo,unsigned index,uint8_t bus,uint8_t slot,uint8_t function)
{
    if(!s || !pdo) return 0;
    int at=member_pdo_of(s,pdo);
    if(at<0) for(unsigned i=0;i<NDIS_NT_MEMBER_PDOS && at<0;i++) if(!s->member_pdo[i].live) at=(int)i;
    if(at<0) return 0;
    s->member_pdo[at]=(__typeof__(s->member_pdo[0])){.pdo=pdo,.bus=bus,.slot=slot,.function=function,.index=(uint8_t)index,.live=true};
    return 1;
}
static uint32_t pdo_capabilities(struct ndis_nt_services *s,uint32_t at,uint32_t *status,int member);
static uint32_t pdo_dispatch(struct ndis_nt_services *s,const uint8_t *stack,uint32_t *status,uint32_t *information,int member)
{
    /* Round 23: IRP_MJ_POWER at the PCI PDO (ReactOS 0.4.15 drivers/bus/pci
     * pdo.c PdoPower): SET_POWER and QUERY_POWER succeed; WAIT_WAKE and
     * POWER_SEQUENCE keep the status the sender set. */
    if(stack[0]==0x16) { if(stack[1]==2 || stack[1]==3) *status=0;return 1; }
    if(stack[0]!=0x1b) { *status=0xc0000010u;return 1; }
    const uint32_t which=pe_u32(stack+4),buffer=pe_u32(stack+8),offset=pe_u32(stack+0xc),length=pe_u32(stack+0x10);
    switch(stack[1]) {
    /* START/QUERY_REMOVE/REMOVE/CANCEL_REMOVE/STOP/QUERY_STOP/CANCEL_STOP and
     * SURPRISE_REMOVAL succeed at the bus driver's PDO (ReactOS PdoPnpControl);
     * the device's decode stays the host's. QUERY_CAPABILITIES fills the
     * caller's DEVICE_CAPABILITIES. */
    case 0x00:case 0x01:case 0x02:case 0x03:case 0x04:case 0x05:case 0x06:case 0x17:*status=0;return 1;
    case 0x09:return pdo_capabilities(s,which,status,member);
    case 0x0f:case 0x10: {                                               /* IRP_MN_READ_CONFIG, WRITE_CONFIG */
        bool write=stack[1]==0x10;uint8_t data[256];unsigned done=0;
        if(which==0 && (member>=0 || s->pci) && offset<256 && length<=256-offset) {
            if(write && length && !rd(s,buffer,data,length)) return 0;
            done=pdo_pci(s,member,write,offset,data,length);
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
/* IRP_MN_QUERY_CAPABILITIES (ReactOS 0.4.15 drivers/bus/pci/pdo.c
 * PdoQueryCapabilities; DEVICE_CAPABILITIES from sdk/include/xdk/iotypes.h,
 * Size 0x40, Version 1): Address (device << 16 | function), UINumber the
 * slot, DeviceD1/DeviceD2 and WakeFromD0-D3 from the PCI power-management
 * capability (PMC bits 9, 10 and PME support 11-15), DeviceState S0 -> D0
 * and every sleeping, hibernate and off state -> D3, wake states
 * unspecified. A record smaller than 0x40 or another version keeps the
 * sender's status. */
static uint32_t pdo_capabilities(struct ndis_nt_services *s,uint32_t at,uint32_t *status,int member)
{
    uint8_t c[0x40];
    if(!rd(s,at,c,sizeof(c))) return 0;
    if(pe_u16(c)<0x40 || pe_u16(c+2)!=1) return 1;
    uint8_t config[256]={0};uint16_t pmc=0;
    const uint32_t slot=member<0?s->pci_slot:s->member_pdo[member].slot,function=member<0?s->pci_function:s->member_pdo[member].function;
    const bool nonpci=member<0 && s->isa;
    if(!nonpci && pdo_pci(s,member,false,0,config,64)==64 && (config[6]&0x10)) {
        unsigned n=pdo_pci(s,member,false,64,config+64,192);
        for(unsigned p=config[0x34]&0xfcu,hops=0;p>=0x40 && p+4<=64u+n && hops<48;hops++) {
            if(config[p]==1) { pmc=pe_u16(config+p+2);break; }
            p=config[p+1]&0xfcu;
        }
    }
    uint32_t flags=pe_u32(c+4)&~0x1e003u;
    if(nonpci && s->isa->origin==NDIS_ISA_PNP) flags|=0x40u; /* IsaPdoQueryCapabilities: UniqueID */
    if(pmc&0x0200u) flags|=1u;                                                 /* DeviceD1 */
    if(pmc&0x0400u) flags|=2u;                                                 /* DeviceD2 */
    if(pmc&0x0800u) flags|=0x2000u;                                            /* WakeFromD0 */
    if(pmc&0x1000u) flags|=0x4000u;
    if(pmc&0x2000u) flags|=0x8000u;
    if(pmc&0x4000u || pmc&0x8000u) flags|=0x10000u;                            /* WakeFromD3 (hot or cold) */
    pe_put32(c+4,flags);pe_put32(c+8,nonpci?UINT32_MAX:slot<<16|function);pe_put32(c+0xc,nonpci?UINT32_MAX:slot);
    pe_put32(c+0x10,0);pe_put32(c+0x14,1);
    for(unsigned i=2;i<7;i++) pe_put32(c+0x10+i*4,4);
    pe_put32(c+0x2c,0);pe_put32(c+0x30,0);
    if(!wr(s,at,c,sizeof(c))) return 0;
    *status=0;return 1;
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
/* fx-ndis round 32: the kernel's control-device layer learns that a
 * request's IRP completed (control_syscall.c wakes its waiters); absent in
 * host models. */
extern void ndis_nt_control_completed(void *context) __attribute__((weak));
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
    if(s->built[b].pnp) { s->pnp_call.status=iosb[0];s->pnp_call.information=iosb[1];s->pnp_call.done=true; }   /* round 25 */
    if(s->built[b].control) {                                            /* round 31: a control-device request */
        for(unsigned i=0;i<NDIS_NT_CONTROL_CALLS;i++) {                  /* round 32: one of several */
            struct ndis_nt_control_call *k=&s->control_call[i];
            if(!k->live || k->done || k->irp!=irp) continue;
            k->status=iosb[0];k->information=iosb[1];k->irp=0;
            __atomic_store_n(&k->done,true,__ATOMIC_RELEASE);
        }
        if(ndis_nt_control_completed) ndis_nt_control_completed(s->context);
    }
    int32_t previous;
    if(user_event && !ndis_nt_event_set(r,user_event,1,&previous)) return 0;
    if(s->built[b].allocated) return 1;
    s->built[b].live=false;
    return ndis_nt_free(r,irp);
}
static int power_release(struct ndis_nt_services *s,int b);
static uint64_t loop_call(struct ndis_nt_services *s,uint32_t arguments,uint32_t identity,uint32_t routine,unsigned n,const uint32_t *args);
static bool dispatch_routine(struct ndis_nt_services *s,uint32_t routine);
/* One walk of completing[w] up to the next call into the driver (its
 * argument count n, the routine and arguments in out[0..n]: a completion
 * routine, n 3; a PoRequestPowerIrp CompletionFunction, n 5), to the top (0,
 * the IRP finished or released), or a fault (-1). */
static int irp_walk(struct ndis_nt_services *s,unsigned w,uint32_t out[6])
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
        /* Round 23: the top driver's location of a PoRequestPowerIrp IRP holds
         * the power manager's own routine (ReactOS PopRequestPowerIrpCompletion):
         * CompletionFunction(DeviceObject, MinorFunction, PowerState, Context,
         * &Irp->IoStatus) from the record location above, then the IRP is freed
         * and the walk ends (STATUS_MORE_PROCESSING_REQUIRED). */
        int b=built_index(s,irp);
        if(b>=0 && s->built[b].power && c==s->built[b].power_location) {
            uint8_t record[NDIS_NT_STACK_LOCATION];
            if(!rd(s,at+NDIS_NT_STACK_LOCATION,record,sizeof(record))) return -1;
            if(!s->built[b].power_routine) return power_release(s,b)?0:-1;
            out[0]=s->built[b].power_routine;out[1]=pe_u32(record+4);out[2]=pe_u32(record+8)&0xffu;out[3]=pe_u32(record+0xc);
            out[4]=pe_u32(record+0x10);out[5]=irp+0x18;
            s->completing[w].call=s->completing[w].power_call=true;return 5;
        }
        if((success && (control&0x40u)) || (!success && (control&0x80u)) || (cancel && (control&0x20u))) {
            uint32_t device=0;
            if(c+1u<=count && !rd(s,at+NDIS_NT_STACK_LOCATION+0x14,&device,4)) return -1;
            if(!routine) return -1;
            out[0]=routine;out[1]=device;out[2]=irp;out[3]=context;
            s->completing[w].call=true;return 3;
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
    s->completing[w].power_call=s->completing[w].request=false;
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
/* Round 23: the devices drivers created (IoCreateDevice). */
static int device_index(struct ndis_nt_services *s,uint32_t device)
{ for(unsigned i=0;i<NDIS_NT_DEVICES;i++) if(s->device[i].live && s->device[i].address==device) return (int)i;return -1; }
static int dispatching_index(struct ndis_nt_services *s,uint32_t irp)
{ for(unsigned i=0;i<NDIS_NT_COMPLETING;i++) if(s->dispatching[i].live && s->dispatching[i].irp==irp) return (int)i;return -1; }
/* The walk's next step written into the loop frame (word 2 the IRP). */
static uint64_t irp_step(struct ndis_nt_services *s,int w,uint32_t arguments)
{
    uint32_t call[6];
    int step=irp_walk(s,(unsigned)w,call);
    if(step<0) { s->completing[w].live=false;return fault(s,"nt-irp-completion"); }
    if(step>0) {
        uint32_t frame[8]={s->completing[w].irp};
        for(int i=0;i<=step;i++) frame[1+i]=call[i];
        return wr(s,arguments+8,frame,(uint32_t)(step+2)*4)?(uint64_t)(uint32_t)step<<32:fault(s,"nt-irp-completion-call");
    }
    s->completing[w].live=false;
    return s->completing[w].request?NDIS_NT_PENDING:s->completing[w].status;
}
/* IofCallDriver(device, irp) (ReactOS 0.4.15 ntoskrnl/io/iomgr/irp.c): the
 * next location becomes current with its DeviceObject; the PCI PDO's
 * dispatch is the kernel's, a driver-created device's is its driver's
 * MajorFunction (called in the driver's context, its NTSTATUS IofCallDriver's
 * result). request: the IRP of a PoRequestPowerIrp (STATUS_PENDING). */
static uint64_t irp_send(struct ndis_nt_services *s,uint32_t device,uint32_t irp,uint32_t arguments,bool request)
{
    struct ndis_nt_runtime *r=s->runtime;
    int b=built_index(s,irp),d=device_index(s,device),member=member_pdo_of(s,device);
    if(b<0) return fault(s,"nt-irp-not-built");
    /* Round 21: the file system's device (file objects) takes no IRP.
     * Round 32 (agent H): a team member's PDO is a PCI PDO too. */
    if(!device || (device!=r->device_pdo && d<0 && member<0 && (!s->fs_device || device!=s->fs_device)) || r->host->irql>2)
        return fault(s,"nt-irp-device");
    if(completing_index(s,irp)>=0) return fault(s,"nt-irp-completion-reentry");
    uint8_t head[NDIS_NT_IRP];
    if(!rd(s,irp,head,NDIS_NT_IRP)) return fault(s,"nt-irp-read");
    uint8_t count=head[0x22],location=head[0x23];
    if(location<2 || location>count+1u || pe_u32(head+0x60)!=irp+NDIS_NT_IRP+(location-1u)*NDIS_NT_STACK_LOCATION)
        return fault(s,"nt-irp-stack"); /* NO_MORE_IRP_STACK_LOCATIONS on Windows */
    location--;uint32_t at=irp+NDIS_NT_IRP+(location-1u)*NDIS_NT_STACK_LOCATION;
    uint8_t stack[NDIS_NT_STACK_LOCATION];
    if(!rd(s,at,stack,sizeof(stack))) return fault(s,"nt-irp-read");
    pe_put32(stack+0x14,device);head[0x23]=location;pe_put32(head+0x60,at);
    if(!wr(s,at+0x14,stack+0x14,4) || !wr(s,irp+0x23,head+0x23,1) || !wr(s,irp+0x60,head+0x60,4)) return fault(s,"nt-irp-write");
    uint32_t routine=0;
    if(d>=0) {
        uint32_t driver=0;
        if(!rd(s,device+8,&driver,4) || !driver || stack[0]>0x1b || !rd(s,driver+0x38+stack[0]*4u,&routine,4))
            return fault(s,"nt-irp-dispatch");
    }
    if(d>=0 && routine) {
        unsigned k=0;while(k<NDIS_NT_COMPLETING && s->dispatching[k].live) k++;
        if(k==NDIS_NT_COMPLETING || dispatching_index(s,irp)>=0) return fault(s,"nt-irp-dispatch-depth");
        s->dispatching[k].irp=irp;s->dispatching[k].live=true;s->dispatching[k].request=request;
        uint32_t frame[4]={irp,routine,device,irp};
        if(!dispatch_routine(s,routine)) return fault(s,"nt-irp-dispatch-routine");
        return wr(s,arguments+8,frame,sizeof(frame))?(uint64_t)2<<32:fault(s,"nt-irp-dispatch");
    }
    /* Round 25: a NULL dispatch entry is IopInvalidDeviceRequest (ReactOS
     * 0.4.15 io/iomgr/driver.c): STATUS_INVALID_DEVICE_REQUEST, completed. */
    uint32_t status=pe_u32(head+0x18),information=pe_u32(head+0x1c);
    if(device!=r->device_pdo && member<0) { status=0xc0000010u;information=0; }
    else if(!pdo_dispatch(s,stack,&status,&information,member)) return fault(s,"nt-irp-buffer");
    uint32_t iosb[2]={status,information};
    if(!wr(s,irp+0x18,iosb,8)) return fault(s,"nt-irp-status");
    /* The PDO completes it: IofCompleteRequest from its location. */
    int w=irp_walk_begin(s,irp,status,location);
    if(w<0) return fault(s,"nt-irp-completion-reentry");
    s->completing[w].request=request;
    return irp_step(s,w,arguments);
}
/* The loop operation: phase 0 IofCallDriver(device, irp), 2
 * IofCompleteRequest(irp, boost), 1 the routine of the last call returned
 * (status; word 2 the IRP). The next call goes to arguments+8. A returning
 * call is the innermost pending one: a completion routine of the IRP before
 * its dispatch routine (the walk began inside the dispatch). */
static uint64_t irp_loop(struct ndis_nt_services *s,const uint32_t *a,uint32_t arguments)
{
    struct ndis_nt_runtime *r=s->runtime;
    int w=-1;
    if(a[0]==1) {
        w=completing_index(s,a[2]);
        if(w<0 || !s->completing[w].call) {
            int d=dispatching_index(s,a[2]);
            if(d<0) return fault(s,"nt-irp-completion-state");
            s->dispatching[d].live=false;
            return s->dispatching[d].request?NDIS_NT_PENDING:a[1];
        }
        s->completing[w].call=false;
        if(s->completing[w].power_call) {
            s->completing[w].power_call=false;s->completing[w].live=false;
            int b=built_index(s,a[2]);
            if(b<0 || !power_release(s,b)) return fault(s,"nt-power-request-release");
            return s->completing[w].request?NDIS_NT_PENDING:s->completing[w].status;
        }
        if(a[1]==NT_MORE_PROCESSING) { s->completing[w].live=false;return s->completing[w].request?NDIS_NT_PENDING:s->completing[w].status; }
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
    } else if(a[0]==0) return irp_send(s,a[1],a[2],arguments,false);
    else return fault(s,"nt-irp-loop-phase");
    return irp_step(s,w,arguments);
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
/* fx-ndis round 27: the bus driver's own service key (bus_parameters, the
 * WDM bus package below whose child NDIS runs) is a second view. Its paths
 * carry NDIS_NT_BUS_VIEW as their first byte ("\1" its root, "\1Parameters"
 * below it); the package's "service/" values serve it, and what the bus
 * driver writes, creates or makes volatile there lives under "bus/" in the
 * host's written-value store (round 28, lead decision 5: persisted in the
 * bus package's own record, as Windows keeps them under its service key). view_of
 * strips the marker: the view's manifest, its store prefix, the path. */
#define NDIS_NT_BUS_VIEW '\001'
/* fx-ndis round 33 (agent C): member driver d's service key (member_service
 * above), marked like the bus view by its first byte (2 + d). */
#define NDIS_NT_MEMBER_VIEW(d) ((char)(2+(d)))
static bool view_marker(char c) { return (unsigned char)c>=1 && (unsigned char)c<2u+NDIS_NT_MEMBER_SERVICES; }
static const struct ndp_manifest *view_of(const struct ndis_nt_services *s,const char **path,const char **prefix)
{
    if((*path)[0]==NDIS_NT_BUS_VIEW) { (*path)++;if(prefix) *prefix="bus/";return s->bus_parameters; }
    if(view_marker((*path)[0])) {                                        /* round 33: a member driver's */
        const unsigned d=(unsigned)(unsigned char)(*path)[0]-2u;(*path)++;
        if(prefix) *prefix=s->member_service[d].prefix;
        return s->member_service[d].parameters;
    }
    if(prefix) *prefix="service/";
    return s->parameters;
}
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
/* fx-ndis round 23: written values (ZwSetValueKey, NdisWriteConfiguration
 * on the service view) live in the package's written-value store under the
 * key "service/<path>"; they are read before the package's own values, as
 * the registry returns the value last written. */
static bool written_key(struct ndis_nt_services *s,const char *path,bool below)
{
    const char *prefix;(void)view_of(s,&path,&prefix);
    size_t n=strlen(path),p=strlen(prefix);struct ndp_value_view v;
    for(unsigned i=0;s->config_value && s->config_value(s->context,i,&v);i++) {
        if(strncmp(v.key,prefix,p)) continue;
        if(!n && below) return true;
        if(ciuki_ndis_ansi_compare(v.key+p,path,1) && !v.key[p+n]) return true;
        if(below && strlen(v.key+p)>n && v.key[p+n]=='\\') {
            char head[128];memcpy(head,v.key+p,n);head[n]=0;
            if(ciuki_ndis_ansi_compare(head,path,0)) return true;
        }
    }
    return false;
}
static int created_index(struct ndis_nt_services *s,const char *path)
{
    for(unsigned i=0;i<NDIS_NT_CREATED_KEYS;i++) if(s->created[i].live && ciuki_ndis_ansi_compare(s->created[i].path,path,0)) return (int)i;
    return -1;
}
/* The store's key of a view path ("service/<path>"); false when too long. */
static bool store_key(const struct ndis_nt_services *s,const char *path,char key[NDIS_CONFIG_KEY])
{
    const bool member=view_marker(path[0]) && path[0]!=NDIS_NT_BUS_VIEW;   /* round 33 (agent C) */
    const char *prefix;(void)view_of(s,&path,&prefix);                  /* round 27: the bus view's own */
    size_t base=strlen(path),p=strlen(prefix);
    /* Round 28: both views have the service view's bound, as the bus
     * driver's values are kept as "service/<path>" in its own record.
     * Round 33: a member driver's prefix adds its tag (config_store.h
     * NDIS_CONFIG_KEY holds it). */
    if(!p || base+(member?p:8u)+1>NDIS_CONFIG_KEY) return false;
    memcpy(key,prefix,p);memcpy(key+p,path,base+1);return true;
}
static bool key_volatile(struct ndis_nt_services *s,const char *path,unsigned op)
{ char key[NDIS_CONFIG_KEY];return s->config_key && store_key(s,path,key) && s->config_key(s->context,key,op); }
/* A key of the view: the package's, one holding a written value (or below
 * it), one ZwCreateKey created this host lifetime, or a volatile key (the
 * boot lifetime, round 24). */
static bool key_exists(struct ndis_nt_services *s,const char *path)
{
    const char *own=path;const struct ndp_manifest *m=view_of(s,&own,0);
    if((m && service_key(m,own)) || written_key(s,path,true) || created_index(s,path)>=0 ||
       key_volatile(s,path,NDIS_CONFIG_KEY_EXISTS)) return true;
    size_t n=strlen(path);
    for(unsigned i=0;i<NDIS_NT_CREATED_KEYS;i++) if(s->created[i].live && strlen(s->created[i].path)>n && s->created[i].path[n]=='\\') {
        char head[128];memcpy(head,s->created[i].path,n);head[n]=0;
        if(ciuki_ndis_ansi_compare(head,path,0)) return true;
    }
    return false;
}
/* The path below the service key that an ANSI name names, relative to an
 * open key (root, its index) or absolute; the NTSTATUS. Components: no empty
 * ones, "." or "..". */
static uint32_t key_resolve(struct ndis_nt_services *s,const char *base_path,const char *ansi,bool representable,char path[128])
{
    uint32_t status=NT_NAME_NOT_FOUND;path[0]=0;size_t produced=strlen(ansi);
    const char *service=s->parameters?s->parameters->service:"";
    const char *bus=s->bus_parameters?s->bus_parameters->service:"";
    /* Round 27: U+0001 marks the bus view internally; no key name of either view holds it.
     * Round 33: U+0002.. mark the member drivers' views alike. */
    for(size_t i=0;i<produced;i++) if(view_marker(ansi[i])) return NT_NAME_NOT_FOUND;
    if(base_path) {
        const bool view_root=view_marker(base_path[0]) && !base_path[1];
        if(!representable) status=NT_NAME_NOT_FOUND;
        else if(produced && ansi[0]!='\\' && strlen(base_path)+1+produced<128) {
            size_t base=strlen(base_path);memcpy(path,base_path,base);
            if(base && !view_root) path[base++]='\\';
            memcpy(path+base,ansi,produced+1);status=0;
        } else if(!produced) { memcpy(path,base_path,strlen(base_path)+1);status=0; }
    } else if(representable && ciuki_ndis_ansi_compare(ansi,service_root,1) && ansi[sizeof(service_root)-1]=='\\') {
        const char *rest=ansi+sizeof(service_root);                     /* past the separator */
        /* View 0 the host's service, 1 the bus driver's, 2+d member driver d's (round 33). */
        for(unsigned view=0;view<2u+NDIS_NT_MEMBER_SERVICES && status;view++) {
            const struct ndp_manifest *member=view>=2?s->member_service[view-2].parameters:0;
            const char *name=view==0?service:view==1?bus:member?member->service:"";size_t n=strlen(name);
            if(!name[0] || !ciuki_ndis_ansi_compare(rest,name,1) || (rest[n] && (rest[n]!='\\' || !rest[n+1]))) continue;
            const char *below=rest[n]?rest+n+1:"";const unsigned mark=view?1u:0u;
            if(strlen(below)+mark<128) { if(mark) path[0]=(char)view;memcpy(path+mark,below,strlen(below)+1);status=0; }
        }
    }
    for(const char *c=view_marker(path[0])?path+1:path;!status && *c;) {
        const char *e=c;while(*e && *e!='\\') e++;
        if(e==c || (e-c==1 && c[0]=='.') || (e-c==2 && c[0]=='.' && c[1]=='.')) status=NT_NAME_NOT_FOUND;
        c=*e?e+1:e;
        if(*e && !*c) status=NT_NAME_NOT_FOUND;
    }
    return status;
}
/* OBJECT_ATTRIBUTES (Length 24, RootDirectory, ObjectName) to a path; the
 * NTSTATUS, or a contained fault (*faulted). */
static uint32_t key_attributes(struct ndis_nt_services *s,uint32_t attributes,char path[128],bool *faulted)
{
    uint32_t attrs[6];struct ndis_nt_string name;uint16_t text[256];char ansi[256];size_t produced,required;
    *faulted=false;
    if(!rd(s,attributes,attrs,24) || attrs[0]!=24 || !rd(s,attrs[2],&name,8) || (name.length&1) || name.length>name.maximum ||
       name.length>sizeof(text) || (name.length && !rd(s,name.buffer,text,name.length))) { *faulted=true;return 0; }
    /* A name the system code page cannot represent names no key of the view. */
    bool representable=ciuki_ansi_from_utf16(ciuki_system_ansi_page(),text,name.length/2,ansi,sizeof(ansi)-1,
                                             &produced,&required)==CIUKI_ANSI_OK;
    if(!representable) produced=0;
    ansi[produced]=0;
    const char *base=0;
    if(attrs[1]) { int root=key_index(s,attrs[1]);if(root<0) return 0xc0000008u;base=s->key[root].path; } /* STATUS_INVALID_HANDLE */
    return key_resolve(s,base,ansi,representable,path);
}
static uint32_t key_handle(struct ndis_nt_services *s,const char *path,uint32_t access,uint32_t *handle)
{
    unsigned slot=0;while(slot<NDIS_NT_OBJECTS && s->key[slot].live) slot++;
    if(slot==NDIS_NT_OBJECTS || s->next_handle==UINT32_MAX) return 0xc000009au;
    *handle=++s->next_handle;s->key[slot].value=*handle;s->key[slot].access=access;s->key[slot].live=true;
    memcpy(s->key[slot].path,path,strlen(path)+1);return 0;
}
static uint64_t zw_open_key(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;char path[128];bool faulted;
    if(r->host->irql) return fault(s,"nt-registry-irql");
    uint32_t status=key_attributes(s,a[2],path,&faulted),handle=0;
    if(faulted) return fault(s,"nt-registry-arguments");
    if(!status && !key_exists(s,path)) status=NT_NAME_NOT_FOUND;
    if(!status) status=key_handle(s,path,a[1],&handle);
    if(!wr(s,a[0],&handle,4)) return fault(s,"nt-registry-output");
    return status;
}
/* ZwCreateKey(KeyHandle, DesiredAccess, ObjectAttributes, TitleIndex,
 * Class, CreateOptions, Disposition) (ReactOS 0.4.15 ntoskrnl/config/
 * ntapi.c NtCreateKey, cmparse.c CmpDoCreate): an existing key is opened
 * (REG_OPENED_EXISTING_KEY 2); otherwise one level is created below an
 * existing parent (REG_CREATED_NEW_KEY 1; a missing parent is
 * STATUS_OBJECT_NAME_NOT_FOUND). Keys lie in the service-key view; a created
 * key persists with the first value written in it (the store keeps values).
 * fx-ndis round 24 (lead decision 1): REG_OPTION_VOLATILE (1) creates a
 * volatile key, kept in memory for the boot with every value written below
 * it and cleared at the next boot, as the Windows registry keeps volatile
 * storage (cmparse.c CmpDoCreateChild); a non-volatile key below a volatile
 * parent is STATUS_CHILD_MUST_BE_VOLATILE (cmparse.c CmpDoCreate); the
 * option is ignored when the key exists. PASSIVE_LEVEL. */
static uint64_t zw_create_key(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;char path[128];bool faulted;
    if(r->host->irql) return fault(s,"nt-registry-irql");
    if(a[5]&~0x0000000fu) { if(!wr(s,a[0],&(uint32_t){0},4)) return fault(s,"nt-registry-output");return NDIS_NT_INVALID; }
    uint32_t status=key_attributes(s,a[2],path,&faulted),handle=0,disposition=2;
    if(faulted) return fault(s,"nt-registry-arguments");
    if(!status && !key_exists(s,path)) {
        char parent[128];size_t n=strlen(path);
        while(n && path[n-1]!='\\') n--;
        memcpy(parent,path,n?n-1:0);parent[n?n-1:0]=0;
        unsigned slot=0;while(slot<NDIS_NT_CREATED_KEYS && s->created[slot].live) slot++;
        bool volatile_key=(a[5]&1u)!=0;
        if(!path[0] || !key_exists(s,parent)) status=NT_NAME_NOT_FOUND;
        else if(!volatile_key && key_volatile(s,parent,NDIS_CONFIG_KEY_TRANSIENT)) status=0xc0000181u; /* STATUS_CHILD_MUST_BE_VOLATILE */
        else if(slot==NDIS_NT_CREATED_KEYS) status=0xc000009au;              /* STATUS_INSUFFICIENT_RESOURCES */
        else if(volatile_key && !key_volatile(s,path,NDIS_CONFIG_KEY_MARK)) status=0xc000009au;
        else { memcpy(s->created[slot].path,path,strlen(path)+1);s->created[slot].live=true;disposition=1; }
    }
    if(!status) status=key_handle(s,path,a[1],&handle);
    if(!wr(s,a[0],&handle,4) || (!status && a[6] && !wr(s,a[6],&disposition,4))) return fault(s,"nt-registry-output");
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
/* The value `name` of the key at path: the written one first, then the
 * package's. Enumeration (name NULL): written values in store order, then
 * the package's that no written value of the same name hides. */
static bool value_valid(const struct ndp_value_view *v)
{ return v->type!=NDP_PRIVATE_KEY && ndp_value_valid(v->type,v->data,v->bytes); }
static bool value_of_key(const struct ndp_value_view *v,const char *prefix,const char *path)
{ size_t p=strlen(prefix);return !strncmp(v->key,prefix,p) && ciuki_ndis_ansi_compare(v->key+p,path,0); }
/* Round 27: written values under the view's store prefix, then the view's
 * package values ("service/" in either package). */
static bool value_find(struct ndis_nt_services *s,const char *path,const char *name,struct ndp_value_view *out)
{
    const char *prefix;const struct ndp_manifest *m=view_of(s,&path,&prefix);
    for(unsigned i=0;s->config_value && s->config_value(s->context,i,out);i++)
        if(value_of_key(out,prefix,path) && ciuki_ndis_ansi_compare(out->name,name,0) && value_valid(out)) return true;
    for(unsigned i=0;m && i<m->parameter_count;i++)
        if(ndp_value_at(m,i,out) && value_of_key(out,"service/",path) && ciuki_ndis_ansi_compare(out->name,name,0) &&
           value_valid(out)) return true;
    return false;
}
static bool value_enumerate(struct ndis_nt_services *s,const char *path,uint32_t index,struct ndp_value_view *out)
{
    const char *prefix;const struct ndp_manifest *m=view_of(s,&path,&prefix);
    for(unsigned i=0;s->config_value && s->config_value(s->context,i,out);i++)
        if(value_of_key(out,prefix,path) && value_valid(out) && !index--) return true;
    for(unsigned i=0;m && i<m->parameter_count;i++) {
        if(!ndp_value_at(m,i,out) || !value_of_key(out,"service/",path) || !value_valid(out)) continue;
        struct ndp_value_view hidden;bool shadowed=false;
        for(unsigned k=0;!shadowed && s->config_value && s->config_value(s->context,k,&hidden);k++)
            shadowed=value_of_key(&hidden,prefix,path) && ciuki_ndis_ansi_compare(hidden.name,out->name,0) && value_valid(&hidden);
        if(!shadowed && !index--) return true;
    }
    return false;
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
        ansi[produced]=0;found=value_find(s,s->key[k].path,ansi,&v);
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
/* ZwSetValueKey(KeyHandle, ValueName, TitleIndex, Type, Data, DataSize)
 * (ReactOS 0.4.15 ntoskrnl/config/ntapi.c NtSetValueKey): the value is
 * stored in the package's written-value store (persisted in its sealed
 * SYSTEM-store record, as NdisWriteConfiguration's values; round 21) and
 * replaces an earlier one of the same name. Strings are kept in the system
 * ANSI code page: a character it cannot represent fails the write
 * (STATUS_INVALID_PARAMETER), as Windows 98's ANSI registry refuses it
 * (round 16 decision 1); REG_SZ and REG_MULTI_SZ gain the terminators they
 * lack. A value larger than the registry's limit is STATUS_INSUFFICIENT_
 * RESOURCES. fx-ndis round 24 (lead decision 1): an empty name (trailing
 * NUL units dropped first, as NtSetValueKey drops them) writes the key's
 * unnamed default value; a value below a volatile key lasts the boot.
 * PASSIVE_LEVEL. */
struct set_source { struct ndis_nt_services *s;uint32_t data,units,bytes;bool wide; };
static int set_fill(void *ctx,uint8_t *out,uint32_t bytes)
{
    struct set_source *c=ctx;
    if(!c->wide) return !bytes || rd(c->s,c->data,out,bytes);
    uint32_t done=0;
    for(uint16_t chunk[64];done<c->units;) {
        uint32_t n=c->units-done;if(n>64) n=64;size_t produced,required;
        if(!rd(c->s,c->data+done*2,chunk,n*2) ||
           ciuki_ansi_from_utf16(ciuki_system_ansi_page(),chunk,n,out+done,bytes-done,&produced,&required)!=CIUKI_ANSI_OK ||
           produced!=n) return 0;
        done+=n;
    }
    while(done<bytes) out[done++]=0;
    return 1;
}
static uint64_t zw_set_value_key(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(r->host->irql) return fault(s,"nt-registry-irql");
    int k=key_index(s,a[0]);
    if(k<0) return 0xc0000008u;
    struct ndis_nt_string name;uint16_t text[256];char ansi[NDIS_CONFIG_NAME];size_t produced,required;
    if(!rd(s,a[1],&name,8) || (name.length&1) || name.length>sizeof(text) ||
       (name.length && !rd(s,name.buffer,text,name.length))) return fault(s,"nt-registry-arguments");
    uint32_t units=name.length/2u;
    while(units && !text[units-1]) units--;
    if(ciuki_ansi_from_utf16(ciuki_system_ansi_page(),text,units,ansi,sizeof(ansi)-1,&produced,&required)!=CIUKI_ANSI_OK)
        return NDIS_NT_INVALID;
    ansi[produced]=0;
    const uint32_t type=a[3],size=a[5];
    struct set_source source={s,a[4],0,size,false};uint32_t bytes=size;
    if(type==NDP_STRING || type==NDP_EXPAND_STRING || type==NDP_MULTI_STRING) {
        if(size&1) return NDIS_NT_INVALID;
        source.wide=true;source.units=size/2;
        /* Trailing terminators already present, then those REG_SZ/REG_MULTI_SZ need. */
        uint16_t last=1,before=1;
        if(source.units>=1 && !rd(s,a[4]+(source.units-1)*2,&last,2)) return fault(s,"nt-registry-arguments");
        if(source.units>=2 && !rd(s,a[4]+(source.units-2)*2,&before,2)) return fault(s,"nt-registry-arguments");
        uint32_t extra=type!=NDP_MULTI_STRING?(last?1:0):(!source.units || last?2:(source.units==1 || before)?1:0);
        bytes=source.units+extra;
    }
    if(bytes>NDP_VALUE_MAX) return 0xc000009au;
    if(!s->config_write) return 0xc000009au;
    char key[NDIS_CONFIG_KEY];
    if(!store_key(s,s->key[k].path,key)) return NDIS_NT_INVALID;
    uint32_t status=s->config_write(s->context,key,ansi,type,bytes,set_fill,&source);
    if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
    if(status==0) { int c=created_index(s,s->key[k].path);if(c>=0) s->created[c].live=false; } /* the value now holds the key */
    return status==0?0:status==0xc000009au?0xc000009au:NDIS_NT_INVALID;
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
/* IoCancelIrp (ReactOS 0.4.15 ntoskrnl/io/iomgr/irp.c; round 23: the cancel
 * routine called back into the driver): under the cancel spin lock
 * (DISPATCH_LEVEL) Irp->Cancel is set and CancelRoutine exchanged with
 * NULL; with a routine (an IRP already completed is
 * CANCEL_STATE_IN_COMPLETED_IRP: a contained fault) CancelIrql records the
 * IRQL and CancelRoutine(current location's DeviceObject, Irp) runs with the
 * lock held, which it releases with IoReleaseCancelSpinLock(CancelIrql)
 * (still held when it returns would deadlock the next cancel on Windows: a
 * contained fault); TRUE. Without one the lock is released; FALSE. */
static uint64_t io_cancel_irp(struct ndis_nt_services *s,const uint32_t *a,uint32_t arguments)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(a[0]==1) {
        int c=-1;for(unsigned i=0;i<NDIS_NT_COMPLETING;i++) if(s->cancel_call[i].live && s->cancel_call[i].irp==a[2]) c=(int)i;
        if(c<0) return fault(s,"nt-irp-cancel-state");
        s->cancel_call[c].live=false;
        return s->cancel_lock?fault(s,"nt-cancel-lock-kept"):1;
    }
    uint32_t irp=0,routine=0,zero=0;uint8_t cancel=1,old=0,head[NDIS_NT_IRP];
    if(a[0]!=0 || !rd(s,arguments+NATIVE_LOOP_STACK,&irp,4)) return fault(s,"nt-irp-cancel");
    if(built_index(s,irp)<0 || r->host->irql>2) return fault(s,"nt-irp-cancel-foreign");
    if(s->cancel_lock || !ndis_nt_raise(r,2,&old)) return fault(s,"nt-cancel-lock-held");
    if(!wr(s,irp+0x24,&cancel,1) || !rd(s,irp+0x38,&routine,4) || !wr(s,irp+0x38,&zero,4) || !rd(s,irp,head,NDIS_NT_IRP))
        return fault(s,"nt-irp-cancel");
    if(!routine) return ndis_nt_lower(r,old)?0:NDIS_NT_INVALID;
    if(head[0x23]>head[0x22]+1u || head[0x23]<1) return fault(s,"nt-irp-cancel-completed");
    uint32_t device=0;
    if(!wr(s,irp+0x25,&old,1) || !rd(s,pe_u32(head+0x60)+0x14,&device,4)) return fault(s,"nt-irp-cancel");
    unsigned c=0;while(c<NDIS_NT_COMPLETING && s->cancel_call[c].live) c++;
    if(c==NDIS_NT_COMPLETING) return fault(s,"nt-irp-cancel-depth");
    s->cancel_call[c].irp=irp;s->cancel_call[c].live=true;s->cancel_lock=true;
    uint32_t args[2]={device,irp};
    return loop_call(s,arguments,irp,routine,2,args);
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
 * NULL) is STATUS_OBJECT_TYPE_MISMATCH, an unknown handle
 * STATUS_INVALID_HANDLE, *Object NULL.
 * fx-ndis round 32 (agent G): ZwOpenKey/ZwCreateKey handles name key
 * objects: ReactOS 0.4.15 ntoskrnl/include/internal/cm.h CM_KEY_BODY {Type
 * CM_KEY_BODY_TYPE 'ky02', KeyControlBlock, NotifyBlock, ProcessID,
 * KeyBodyList} (24 bytes, the x86 free-build layout; ReactOS's own
 * KcbLocked flag is not part of it), made at the first reference (the
 * KeyControlBlock is not modelled: NULL; ProcessID the System process, 4;
 * KeyBodyList an empty list), one reference per call, the handle's granted
 * access in HandleInformation. Its type is CmKeyObjectType, which no driver
 * of the owner's pack imports (round 32 census): any non-NULL ObjectType is
 * another type, STATUS_OBJECT_TYPE_MISMATCH, as ReactOS ob/obref.c
 * ObReferenceObjectByHandle answers a type that is not the object's. */
static uint64_t key_reference_by_handle(struct ndis_nt_services *s,const uint32_t *a,int k)
{
    struct ndis_nt_runtime *r=s->runtime;uint32_t none=0;
    if(a[2]) return wr(s,a[4],&none,4)?0xc0000024u:fault(s,"nt-object-output");
    int o=-1;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->key_object[i].live && !s->key_object[i].closed && s->key_object[i].handle==a[0]) o=(int)i;
    if(o<0) {
        unsigned slot=0;while(slot<NDIS_NT_OBJECTS && s->key_object[slot].live) slot++;
        uint32_t at=slot<NDIS_NT_OBJECTS?ndis_nt_pool(r,0,24,0x2079654bu):0;    /* 'Key ' */
        if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
        if(!at) return wr(s,a[4],&none,4)?NT_STATUS_INSUFFICIENT_RESOURCES:fault(s,"nt-object-output");
        uint32_t body[6]={0x6b793032u,0,0,4,at+16,at+16};
        if(!wr(s,at,body,sizeof(body))) return fault(s,"nt-object-write");
        s->key_object[slot]=(__typeof__(s->key_object[0])){.address=at,.handle=a[0],.live=true};o=(int)slot;
    }
    if(s->key_object[o].references==UINT32_MAX) return fault(s,"nt-object-overflow");
    s->key_object[o].references++;
    uint32_t info[2]={0,s->key[k].access};
    if(!wr(s,a[4],&s->key_object[o].address,4) || (a[5] && !wr(s,a[5],info,8))) return fault(s,"nt-object-output");
    return 0;
}
/* A key object's last reference after its handle closed frees it. */
static int key_object_release(struct ndis_nt_services *s,int o)
{
    s->key_object[o].live=false;return ndis_nt_free(s->runtime,s->key_object[o].address)?1:-1;
}
/* ObfDereferenceObject/ObfReferenceObject of a key object; as
 * file_object_reference. */
static int key_object_reference(struct ndis_nt_services *s,uint32_t object,bool add,uint32_t *count)
{
    int o=-1;for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->key_object[i].live && s->key_object[i].address==object) o=(int)i;
    if(o<0) return 0;
    if(add) { if(s->key_object[o].references==UINT32_MAX) return -1;s->key_object[o].references++; }
    else {
        if(!s->key_object[o].references) return -1;
        if(!--s->key_object[o].references && s->key_object[o].closed && key_object_release(s,o)<0) return -1;
    }
    *count=s->key_object[o].live?s->key_object[o].references:0;return 1;
}
static uint64_t ob_reference_by_handle(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;uint32_t none=0;
    if(r->host->irql>1 || !a[4]) return fault(s,"nt-object-reference-arguments");
    int h=-1;for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->handle[i].live && s->handle[i].value==a[0]) h=(int)i;
    if(h<0) for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->key[i].live && s->key[i].value==a[0]) return key_reference_by_handle(s,a,(int)i);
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
/* fx-ndis round 27: IoGetDeviceProperty on the bus child NDIS is attached
 * to, from its devnode as ReactOS 0.4.15 pnpmgr.c IoGetDeviceProperty
 * reads it: the bus information PiInitializeDevNode recorded (BusTypeGuid,
 * LegacyBusType, BusNumber: STATUS_OBJECT_NAME_NOT_FOUND without one), the
 * enumerator (the instance path up to its first separator), the
 * capabilities' Address (none when MAXULONG), the boot configuration
 * (REG_RESOURCE_LIST; success with 0 bytes when there is none, as ReactOS
 * does; round 29: the translated form answers STATUS_NOT_SUPPORTED as
 * Windows XP does), the removal policy
 * from the capabilities (SurpriseRemovalOK, Removable), and the registry
 * values Setup wrote for the installed child package (DeviceDesc the INF's
 * name, else the bus driver's device text; Class and ClassGUID; Driver
 * "{ClassGUID}\0000"; LocationInformation the bus driver's text). The PDO
 * a bus driver created without a name has an empty object name. */
static unsigned wide_list(uint8_t *out,const char *list,unsigned cap)
{
    unsigned at=0;
    for(const char *id=list;id && *id;id+=strlen(id)+1) { at=wide_ascii(out,at,id,cap-2);if(at>cap-2) return cap+1; }
    out[at++]=0;out[at++]=0;return at;
}
static uint64_t devnode_property(struct ndis_nt_services *s,const uint32_t *a,
                                 const __typeof__(((struct ndis_nt_services *)0)->child) *c)
{
    uint8_t out[1024];unsigned bytes=0;char text[96];size_t produced=0,required=0;
    switch(a[1]) {
    case 0:
        if(c->name && c->name[0]) {
            if(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),c->name,strlen(c->name)+1,out,sizeof(out),&produced,&required)!=CIUKI_ANSI_OK)
                return 0xc0000034u;
            bytes=(unsigned)produced;break;
        }
        if(!c->description || !c->description[0]) return 0xc0000034u;
        while(bytes/2<NDIS_NT_CHILD_TEXT && c->description[bytes/2]) { memcpy(out+bytes,&c->description[bytes/2],2);bytes+=2; }
        out[bytes++]=0;out[bytes++]=0;break;
    case 1:case 2: {
        const char *list=a[1]==1?c->hardware:c->compatible;
        if(!list || !list[0]) return 0xc0000034u;
        bytes=wide_list(out,list,sizeof(out));break;
    }
    case 3:
        if(!c->boot_bytes) return 0xc0000034u;
        if(c->boot_bytes>sizeof(out)) return fault(s,"nt-device-property-size");
        memcpy(out,c->boot,c->boot_bytes);bytes=c->boot_bytes;break;
    case 4:
        /* Round 29 (lead decision 3): DevicePropertyBootConfigurationTranslated
         * answers STATUS_NOT_SUPPORTED, as Windows XP does (OSR NTDEV,
         * "IoGetDeviceProperty in Windows XP", 2010-12-14: XP returns
         * STATUS_NOT_SUPPORTED, Vista and 7 return the list); the pack's
         * drivers are of XP's generation. This supersedes round 28's
         * translated answer. ndis_pnp_translate stays as the HAL's
         * translation (tested), but no property returns it. */
        return 0xc00000bbu;
    case 5:case 6:case 7:
        if(!c->class_guid || !c->class_guid[0]) return 0xc0000034u;
        if(a[1]==5) { bytes=wide_ascii(out,0,c->class_name,sizeof(out));break; }
        { struct nt_text t={text,sizeof(text),0};tx_s(&t,c->class_guid);if(a[1]==7) tx_s(&t,"\\0000");bytes=wide_ascii(out,0,text,sizeof(out)); }
        break;
    case 10:
        if(!c->location || !c->location[0]) return 0xc0000034u;
        while(bytes/2<NDIS_NT_CHILD_TEXT && c->location[bytes/2]) { memcpy(out+bytes,&c->location[bytes/2],2);bytes+=2; }
        out[bytes++]=0;out[bytes++]=0;break;
    case 11:out[0]=out[1]=0;bytes=2;break;                            /* an unnamed PDO: the empty name */
    case 12:if(!c->bus_info) return 0xc0000034u;memcpy(out,c->bus_guid,16);bytes=16;break;
    case 13:if(!c->bus_info || c->legacy_bus==0xffffffffu) return 0xc0000034u;pe_put32(out,c->legacy_bus);bytes=4;break;
    case 14:if(!c->bus_info || (c->bus_number&0x80000000u)) return 0xc0000034u;pe_put32(out,c->bus_number);bytes=4;break;
    case 15: {
        if(!c->device_id) return 0xc0000034u;
        unsigned n=0;while(c->device_id[n] && c->device_id[n]!='\\' && n<sizeof(text)-1) { text[n]=c->device_id[n];n++; }
        text[n]=0;bytes=wide_ascii(out,0,text,sizeof(out));break;
    }
    case 16:if(!c->address_ok) return 0xc0000034u;pe_put32(out,c->address);bytes=4;break;
    case 18:pe_put32(out,0);bytes=4;break;                              /* InstallStateInstalled: NDIS is bound */
    case 19:pe_put32(out,c->capabilities&0x200u?3u:c->capabilities&0x10u?2u:1u);bytes=4;break;
    case 8:case 9:case 17:return 0xc0000034u;                           /* Manufacturer, FriendlyName, UINumber */
    default:return 0xc00000f0u;
    }
    if(bytes>sizeof(out)) return fault(s,"nt-device-property-size");
    if(!wr(s,a[4],&bytes,4)) return fault(s,"nt-device-property-output");
    if(a[2]<bytes) return 0xc0000023u;
    return !bytes || wr(s,a[3],out,bytes)?0:fault(s,"nt-device-property-output");
}
static uint64_t io_device_property(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(r->host->irql || !a[4]) return fault(s,"nt-device-property-arguments");
    if(a[0] && a[0]==s->child.pdo && a[0]==r->device_child) return devnode_property(s,a,&s->child);   /* round 27 */
    if(s->isa && a[0] && a[0]==r->device_pdo) {
        /* Round 34: no synthetic PCI configuration access for an ISA PDO.
         * IoGetDeviceProperty returns the enumerator's devnode values. */
        static const uint8_t isapnp[16]={0x54,0xf8,0x76,0xe6,0x7d,0xd8,0xd0,0x11,0x92,0xb2,0,0xa0,0xc9,5,0x5f,0xc5};
        static const uint8_t internal[16]={0x73,0xea,0x30,0x15,0x6b,8,0xd1,0x11,0xa0,0x9f,0,0xc0,0x4f,0xc3,0x40,0xb1};
        static const uint8_t acpi[16]={0x8a,0xa0,0x91,0xb0,0x97,0xba,0xd0,0x11,0xbd,0x14,0,0xaa,0,0xb7,0xb3,0x2a};
        uint8_t boot[20+NDIS_CM_ASSIGNED*16];uint32_t bytes=0;
        if(s->isa_resources && !ndis_cm_resource_list(s->isa_resources,boot,sizeof(boot),&bytes))
            return fault(s,"nt-isa-resource-list");
        __typeof__(s->child) c={.device_id=s->isa->device_id,.hardware=s->isa->hardware_ids,
            .compatible=s->isa->compatible_ids,.name=s->parameters?s->parameters->name:NULL,
            .class_name=s->parameters && s->parameters->class_name[0]?s->parameters->class_name:"Net",
            .class_guid=s->parameters && s->parameters->class_guid[0]?s->parameters->class_guid:"{4D36E972-E325-11CE-BFC1-08002BE10318}",
            .boot=boot,.boot_bytes=bytes,.bus_info=true,.legacy_bus=s->isa->origin==NDIS_ISA_ACPI?13u:1u,
            .bus_guid=s->isa->origin==NDIS_ISA_PNP?isapnp:s->isa->origin==NDIS_ISA_ACPI?acpi:internal};
        if(bytes && s->isa->origin==NDIS_ISA_ACPI) pe_put32(boot+4,0); /* ACPI boot resources: Internal */
        return devnode_property(s,a,&c);
    }
    /* Round 27: a device object without a devnode (NDIS's FDO, the file
     * system's, one a driver created: ReactOS "Only PDOs can call this"). */
    /* Round 32 (agent H): a team member's own PDO answers for its function. */
    const int member=member_pdo_of(s,a[0]);
    if(a[0]!=r->device_pdo && member<0) return a[0] && (a[0]==r->device_fdo || a[0]==s->fs_device || device_index(s,a[0])>=0)?NT_STATUS_INVALID_DEVICE_REQUEST:
                                                                                            fault(s,"nt-device-property-device");
    const uint32_t pci_bus=member<0?s->pci_bus:s->member_pdo[member].bus,pci_slot=member<0?s->pci_slot:s->member_pdo[member].slot,
                   pci_function=member<0?s->pci_function:s->member_pdo[member].function;
    uint8_t config[64]={0},out[1024];unsigned bytes=0;char text[96];
    if(pdo_pci(s,member,false,0,config,64)!=64) return fault(s,"nt-device-property-config");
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
        /* Round 32 (agent H): every adapter its own driver key (a member: NNNN after the first adapter's). */
        if(a[1]==7) { tx_s(&t,net_guid);tx_s(&t,"\\");tx_x(&t,member<0?0u:s->member_pdo[member].index+1u,4); }
        else if(a[1]==10) { tx_s(&t,"PCI bus ");tx_u(&t,pci_bus);tx_s(&t,", device ");tx_u(&t,pci_slot);
                            tx_s(&t,", function ");tx_u(&t,pci_function); }
        else { unsigned number=(unsigned)pci_bus*256u+pci_slot*8u+pci_function;tx_s(&t,"\\Device\\NTPNP_PCI");
               for(unsigned d=1000;d;d/=10) { char c[2]={(char)('0'+number/d%10),0};tx_s(&t,c); } }
        bytes=wide_ascii(out,0,text,sizeof(out));break;
    }
    case 12: {                                                         /* GUID_BUS_TYPE_PCI */
        static const uint8_t pci[16]={0xb0,0xdf,0xeb,0xc8,0x10,0xb5,0xd0,0x11,0x80,0xe5,0x00,0xa0,0xc9,0x25,0x42,0xe3};
        memcpy(out,pci,16);bytes=16;break;
    }
    case 13:pe_put32(out,5);bytes=4;break;                              /* PCIBus */
    case 14:pe_put32(out,pci_bus);bytes=4;break;
    case 15:bytes=wide_ascii(out,0,"PCI",sizeof(out));break;
    case 16:pe_put32(out,pci_slot<<16|pci_function);bytes=4;break;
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
/* ---- fx-ndis round 23: NVNRM.SYS's interrupt object and DMA adapter ------
 * The callback loop's call: identity, routine and n stdcall arguments into
 * the frame (words 2..), EDX n. */
static uint64_t loop_call(struct ndis_nt_services *s,uint32_t arguments,uint32_t identity,uint32_t routine,unsigned n,const uint32_t *args)
{
    uint32_t frame[8];
    if(!n || n>6 || !ntimage_executable(s->runtime->host->image,routine)) return fault(s,"nt-loop-call");
    frame[0]=identity;frame[1]=routine;
    for(unsigned i=0;i<n;i++) frame[2+i]=args[i];
    return wr(s,arguments+8,frame,(2+n)*4)?(uint64_t)n<<32:fault(s,"nt-loop-call");
}
/* IoConnectInterrupt (ReactOS 0.4.15 ntoskrnl/io/iomgr/irq.c; KeInitialize/
 * KeConnectInterrupt from ke/i386/irqobj.c): *InterruptObject is NULL until
 * success; one processor (ProcessorEnableMask & KeActiveProcessors, here 1)
 * or STATUS_INVALID_PARAMETER; KeConnectInterrupt refuses Irql above
 * HIGH_LEVEL, SynchronizeIrql below Irql and FloatingSave on x86
 * (STATUS_INVALID_PARAMETER). The KINTERRUPT (Type InterruptObject 22, Size
 * 0x1E4, ServiceRoutine, ServiceContext, its own SpinLock as ActualLock
 * unless one is given, Vector, Irql, SynchronizeIrql, Mode, ShareVector,
 * Number 0, TickCount and DispatchCount MAXULONG, Connected) lies in host
 * pool (ExFreePool on it is a contained fault); CiukiOS delivers the
 * interrupt, so DispatchCode is not used. The host's line is the only one it
 * can connect (driver isolation: the vector and IRQL the x86 HAL translates
 * its line to, 0x30+L and 27-L, as the CM_RESOURCE_LIST reports); another
 * vector fails like an unconnectable vector (STATUS_INVALID_PARAMETER).
 * Round 24 (lead decision 2): several objects may connect to the line; they
 * chain as KeConnectInterrupt chains them (ShareVector on every one and the
 * same Mode, else STATUS_INVALID_PARAMETER; the native owner applies the
 * rule across the NDIS MiniportISR too), at most NDIS_NT_INTERRUPTS per host
 * (STATUS_INSUFFICIENT_RESOURCES past it). PASSIVE_LEVEL. */
static uint64_t connect_interrupt(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(r->host->irql) return fault(s,"nt-interrupt-irql");
    if(!wr(s,a[0],&(uint32_t){0},4)) return fault(s,"nt-interrupt-output");
    const uint8_t irql=(uint8_t)a[5],sync=(uint8_t)a[6];
    if(!(a[9]&1u) || irql>31 || sync>31 || sync<irql || (a[10]&0xffu) || a[7]>1) return NDIS_NT_INVALID;
    unsigned line=s->irq_line;
    if(s->isa_resources) {
        line=0;
        for(unsigned i=0;i<s->isa_resources->count;i++) {
            const struct ndis_cm_item *x=&s->isa_resources->item[i];
            if(x->type==NDIS_CM_IRQ && x->start>0 && x->start<16 && a[4]==0x30u+x->start) line=x->start;
        }
    }
    if(!line || a[4]!=0x30u+line || irql!=27u-line || !s->connect) {
        if(s->debug) s->debug(s->context,"IoConnectInterrupt: not the host's interrupt line");
        return NDIS_NT_INVALID;
    }
    if(!ntimage_executable(r->host->image,a[1])) return fault(s,"nt-interrupt-routine");
    unsigned slot=0;while(slot<NDIS_NT_INTERRUPTS && s->interrupt[slot].live) slot++;
    if(slot==NDIS_NT_INTERRUPTS) return 0xc000009au;
    uint32_t object=ndis_nt_host_pool(r,NDIS_NT_KINTERRUPT,0x746e4b49u);   /* 'IKnt' */
    if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
    if(!object) return 0xc000009au;
    uint8_t k[0x3c]={0};
    pe_put16(k,22);pe_put16(k+2,NDIS_NT_KINTERRUPT);pe_put32(k+4,object+4);pe_put32(k+8,object+4);
    pe_put32(k+0x0c,a[1]);pe_put32(k+0x10,a[2]);pe_put32(k+0x18,UINT32_MAX);pe_put32(k+0x1c,a[3]?a[3]:object+0x14);
    pe_put32(k+0x24,a[4]);k[0x28]=irql;k[0x29]=sync;k[0x2b]=1;k[0x2d]=(uint8_t)(a[8]!=0);pe_put32(k+0x30,a[7]);
    pe_put32(k+0x38,UINT32_MAX);
    uint8_t zero[64]={0};
    for(uint32_t at=0x3c;at<NDIS_NT_KINTERRUPT;at+=64) {
        uint32_t n=NDIS_NT_KINTERRUPT-at>64?64:NDIS_NT_KINTERRUPT-at;
        if(!wr(s,object+at,zero,n)) return fault(s,"nt-interrupt-object");
    }
    if(!wr(s,object,k,sizeof(k))) return fault(s,"nt-interrupt-object");
    if(!s->connect(s->context,true,a[1],a[2],object,a[8]!=0,a[7]==1)) {
        ndis_nt_host_free(r,object);
        if(s->debug && ndis_host_live(r->host)) s->debug(s->context,"IoConnectInterrupt: the line's routines do not share it in this mode");
        return ndis_host_live(r->host)?NDIS_NT_INVALID:NDIS_NT_CANCELLED;
    }
    s->interrupt[slot].address=object;s->interrupt[slot].live=true;
    return wr(s,a[0],&object,4)?0:fault(s,"nt-interrupt-output");
}
/* IoDisconnectInterrupt: the routine is not called again once it returns
 * (the line is masked and drained first); the object is freed. */
static uint64_t disconnect_interrupt(struct ndis_nt_services *s,uint32_t object)
{
    struct ndis_nt_runtime *r=s->runtime;unsigned slot=0;
    while(slot<NDIS_NT_INTERRUPTS && !(s->interrupt[slot].live && s->interrupt[slot].address==object)) slot++;
    if(r->host->irql || slot==NDIS_NT_INTERRUPTS) return fault(s,"nt-interrupt-disconnect");
    if(!s->connect(s->context,false,0,0,object,false,false)) return fault(s,"nt-interrupt-drain");
    s->interrupt[slot].live=false;ndis_nt_host_free(r,object);return 0;
}
/* IoGetDmaAdapter(PhysicalDeviceObject, DeviceDescription, NumberOfMap
 * Registers) (ReactOS 0.4.15 hal/halx86/generic/dma.c HalGetAdapter): the
 * PCI bus driver's PDO (the only bus of the isolated host); DEVICE_
 * DESCRIPTION Version up to 2; the device is a PCI bus master (an isolated
 * host is given no system 8237 channel: a slave description gets NULL).
 * MapRegistersPerChannel is BYTES_TO_PAGES(MaximumLength & MAXLONG) + 1,
 * returned in *NumberOfMapRegisters. No map register is ever needed: every
 * page a CiukiOS driver host can give its device lies in its pinned pool
 * below 4 GiB, so transfers map directly (the HAL's case for scatter/gather
 * PCI masters; MapRegisterBase NULL). The DMA_ADAPTER (Version 1, Size,
 * DmaOperations) and the one DMA_OPERATIONS table (Size 0x34, the twelve
 * NT 5.0 members) lie in host pool. PASSIVE_LEVEL. */
enum { DMA_PUT=0,DMA_ALLOCATE_COMMON,DMA_FREE_COMMON,DMA_ALLOCATE_CHANNEL,DMA_FLUSH,DMA_FREE_CHANNEL,DMA_FREE_MAP,
       DMA_MAP,DMA_ALIGNMENT,DMA_COUNTER,DMA_GET_SG,DMA_PUT_SG };
static int dma_index(struct ndis_nt_services *s,uint32_t adapter)
{ for(unsigned i=0;i<NDIS_NT_DMA_ADAPTERS;i++) if(s->dma[i].live && s->dma[i].address==adapter) return (int)i;return -1; }
static uint64_t get_dma_adapter(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;uint8_t d[40];
    if(r->host->irql || !a[1] || !a[2] || !rd(s,a[1],d,sizeof(d))) return fault(s,"nt-dma-arguments");
    const uint32_t version=pe_u32(d),maximum=pe_u32(d+32)&0x7fffffffu;
    if(!a[0] || (a[0]!=r->device_pdo && member_pdo_of(s,a[0])<0)) {               /* round 32: a member's PDO too */
        if(s->debug) s->debug(s->context,"IoGetDmaAdapter: not the PCI device's PDO");
        return 0;
    }
    if(version>2 || !d[4]) {
        if(s->debug) s->debug(s->context,"IoGetDmaAdapter: system (slave) DMA is not given to a driver host");
        return 0;
    }
    unsigned slot=0;while(slot<NDIS_NT_DMA_ADAPTERS && s->dma[slot].live) slot++;
    if(slot==NDIS_NT_DMA_ADAPTERS) return 0;
    if(!s->dma_operations) {
        static const uint8_t member[12]={OP_PUT_DMA_ADAPTER,OP_ALLOCATE_COMMON_BUFFER,OP_FREE_COMMON_BUFFER,
            OP_ALLOCATE_ADAPTER_CHANNEL,OP_FLUSH_ADAPTER_BUFFERS,OP_FREE_ADAPTER_CHANNEL,OP_FREE_MAP_REGISTERS,
            OP_MAP_TRANSFER,OP_GET_DMA_ALIGNMENT,OP_READ_DMA_COUNTER,OP_GET_SCATTER_GATHER,OP_PUT_SCATTER_GATHER};
        uint32_t table[13];table[0]=NDIS_NT_DMA_OPERATIONS;
        for(unsigned i=0;i<12;i++) table[1+i]=s->veneer_base+member[i]*32u;
        uint32_t at=ndis_nt_host_pool(r,NDIS_NT_DMA_OPERATIONS,0x4f616d44u);  /* 'DmaO' */
        if(!ndis_host_live(r->host)) return 0;
        if(!at) return 0;
        if(!wr(s,at,table,sizeof(table))) return fault(s,"nt-dma-operations");
        s->dma_operations=at;
    }
    uint32_t adapter=ndis_nt_host_pool(r,NDIS_NT_DMA_ADAPTER,0x41616d44u); /* 'DmaA' */
    if(!ndis_host_live(r->host)) return 0;
    if(!adapter) return 0;
    uint32_t record[4]={1u|(NDIS_NT_DMA_ADAPTER<<16),s->dma_operations,0x616d6443u,0};
    uint32_t registers=(maximum>>12)+((maximum&4095u)!=0)+1u;
    if(!wr(s,adapter,record,sizeof(record)) || !wr(s,a[2],&registers,4)) return fault(s,"nt-dma-adapter");
    s->dma[slot]=(struct ndis_nt_dma){adapter,registers,true,true,d[5]!=0,false};
    return adapter;
}
/* HalPutDmaAdapter: the adapter (and the scatter/gather lists it still
 * lends) released. */
static uint64_t put_dma_adapter(struct ndis_nt_services *s,uint32_t adapter)
{
    struct ndis_nt_runtime *r=s->runtime;int i=dma_index(s,adapter);
    if(i<0 || r->host->irql) return fault(s,"nt-dma-adapter");
    for(unsigned k=0;k<NDIS_NT_OBJECTS;k++) if(s->sg[k].live && s->sg[k].adapter==adapter) { ndis_nt_host_free(r,s->sg[k].address);s->sg[k].live=false; }
    s->dma[i].live=false;ndis_nt_host_free(r,adapter);return 0;
}
/* HalAllocateCommonBuffer: MmAllocateContiguousMemorySpecifyCache below the
 * adapter's highest address (4 GiB), crossing no 4 GiB multiple (a bus
 * master), cached or not (served write-back, round 21 decision 2);
 * *LogicalAddress the physical address. HalFreeCommonBuffer frees it. */
static uint64_t allocate_common(struct ndis_nt_services *s,const uint32_t *a)
{
    if(dma_index(s,a[0])<0) return fault(s,"nt-dma-adapter");
    const uint32_t args[8]={a[1],0,0,UINT32_MAX,0,0,1,a[3]&0xffu?1u:0u};
    uint32_t at=(uint32_t)contiguous_allocate(s,args),physical=0;
    if(!ndis_host_live(s->runtime->host)) return 0;
    if(!at) return 0;
    if(!ndis_nt_pool_physical(s->runtime,at,1,&physical,NULL)) return fault(s,"nt-dma-common");
    uint32_t logical[2]={physical,0};
    return wr(s,a[2],logical,8)?at:fault(s,"nt-dma-common-output");
}
static uint64_t free_common(struct ndis_nt_services *s,const uint32_t *a)
{
    if(dma_index(s,a[0])<0) return fault(s,"nt-dma-adapter");
    const uint32_t args[3]={a[4],a[1],a[5]&0xffu?1u:0u};
    return contiguous_free(s,args);
}
/* IoMapTransfer with MapRegisterBase NULL (ReactOS: a scatter/gather bus
 * master): the physical address of CurrentVa, *Length cut to the bytes that
 * stay physically contiguous. The pages must be the host's pinned pool
 * (every buffer an MDL of this host describes); anything else is a contained
 * fault (a device would DMA into memory nobody pinned). */
static uint32_t contiguous_bytes(struct ndis_nt_services *s,uint32_t va,uint32_t length,uint32_t *physical)
{
    if(!length || !ndis_nt_pool_physical(s->runtime,va,1,physical,NULL)) return 0;
    uint32_t n=length;
    if(ndis_nt_pool_physical(s->runtime,va,n,physical,NULL)) return n;
    n=4096u-(va&4095u);if(n>length) n=length;
    while(n<length) {
        uint32_t next=n+4096u>length?length:n+4096u;
        if(!ndis_nt_pool_physical(s->runtime,va,next,physical,NULL)) break;
        n=next;
    }
    (void)ndis_nt_pool_physical(s->runtime,va,n,physical,NULL);
    return n;
}
static uint64_t map_transfer(struct ndis_nt_services *s,const uint32_t *a)
{
    uint32_t length,physical=0;
    if(dma_index(s,a[0])<0 || a[2] || !rd(s,a[4],&length,4)) return fault(s,"nt-dma-map");
    uint32_t n=contiguous_bytes(s,a[3],length,&physical);
    if(!n) return fault(s,"nt-dma-map-foreign");
    return wr(s,a[4],&n,4)?physical:fault(s,"nt-dma-map");
}
/* The device object's CurrentIrp (DEVICE_OBJECT +0x14) for an
 * ExecutionRoutine. */
static int current_irp(struct ndis_nt_services *s,uint32_t device,uint32_t *irp)
{
    uint8_t object[0x18];
    *irp=0;
    if(!device) return 1;
    if(!rd(s,device,object,sizeof(object)) || pe_u16(object)!=3) return 0;
    *irp=pe_u32(object+0x14);return 1;
}
static int dma_call_index(struct ndis_nt_services *s,uint32_t identity)
{ return identity>=1 && identity<=NDIS_NT_COMPLETING && s->dma_call[identity-1].live?(int)identity-1:-1; }
/* AllocateAdapterChannel(DmaAdapter, DeviceObject, NumberOfMapRegisters,
 * ExecutionRoutine, Context) (ReactOS HalAllocateAdapterChannel): more map
 * registers than the channel has is STATUS_INSUFFICIENT_RESOURCES; otherwise
 * ExecutionRoutine(DeviceObject, CurrentIrp, MapRegisterBase NULL, Context)
 * runs now (DISPATCH_LEVEL caller) and its IO_ALLOCATION_ACTION decides
 * whether the channel stays held (KeepObject 1) until IoFreeAdapterChannel.
 * A request while the channel is held would wait in the adapter's queue on
 * Windows; one host has one device, so it is the driver's own second
 * request: STATUS_INSUFFICIENT_RESOURCES. */
static uint64_t allocate_channel(struct ndis_nt_services *s,const uint32_t *a,uint32_t arguments)
{
    if(a[0]==1) {
        int c=dma_call_index(s,a[2]);
        if(c<0 || s->dma_call[c].kind!=1) return fault(s,"nt-dma-channel-state");
        int i=dma_index(s,s->dma_call[c].adapter);
        s->dma_call[c].live=false;
        if(i<0) return fault(s,"nt-dma-channel-adapter");
        if(a[1]==1) s->dma[i].channel=true;
        else if(a[1]!=2 && a[1]!=3) return fault(s,"nt-dma-channel-action");
        return 0;
    }
    uint32_t p[5],irp;
    if(a[0]!=0 || s->runtime->host->irql>2 || !rd(s,arguments+NATIVE_LOOP_STACK,p,20)) return fault(s,"nt-dma-channel");
    int i=dma_index(s,p[0]);
    if(i<0 || !current_irp(s,p[1],&irp)) return fault(s,"nt-dma-channel");
    if(p[2]>s->dma[i].map_registers || s->dma[i].channel) return 0xc000009au;
    unsigned c=0;while(c<NDIS_NT_COMPLETING && s->dma_call[c].live) c++;
    if(c==NDIS_NT_COMPLETING) return 0xc000009au;
    s->dma_call[c]=(struct ndis_nt_dma_call){p[0],0,1,true};
    uint32_t args[4]={p[1],irp,0,p[4]};
    return loop_call(s,arguments,c+1,p[3],4,args);
}
/* GetScatterGatherList(DmaAdapter, DeviceObject, Mdl, CurrentVa, Length,
 * ExecutionRoutine, Context, WriteToDevice) (ReactOS HalGetScatterGatherList,
 * HalpScatterGatherAdapterControl): the SCATTER_GATHER_LIST (NumberOfElements,
 * Reserved, then Address/Length/Reserved per element: one per physically
 * contiguous piece) is built in host pool and ExecutionRoutine(DeviceObject,
 * CurrentIrp, ScatterGather, Context) is called; more pages than the
 * channel's map registers is STATUS_INSUFFICIENT_RESOURCES.
 * PutScatterGatherList releases the list. */
static uint64_t get_scatter_gather(struct ndis_nt_services *s,const uint32_t *a,uint32_t arguments)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(a[0]==1) {
        int c=dma_call_index(s,a[2]);
        if(c<0 || s->dma_call[c].kind!=2) return fault(s,"nt-dma-sg-state");
        s->dma_call[c].live=false;return 0;
    }
    uint32_t p[8],irp;
    if(a[0]!=0 || r->host->irql>2 || !rd(s,arguments+NATIVE_LOOP_STACK,p,32)) return fault(s,"nt-dma-sg");
    int i=dma_index(s,p[0]);
    if(i<0 || !current_irp(s,p[1],&irp) || !p[4]) return fault(s,"nt-dma-sg");
    uint32_t pages=(uint32_t)((((uint64_t)(p[3]&4095u)+p[4]+4095u))>>12);
    if(pages>s->dma[i].map_registers) return 0xc000009au;
    unsigned slot=0;while(slot<NDIS_NT_OBJECTS && s->sg[slot].live) slot++;
    unsigned c=0;while(c<NDIS_NT_COMPLETING && s->dma_call[c].live) c++;
    if(slot==NDIS_NT_OBJECTS || c==NDIS_NT_COMPLETING) return 0xc000009au;
    uint32_t list=ndis_nt_host_pool(r,8u+pages*16u,0x4c476353u);           /* 'ScGL' */
    if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
    if(!list) return 0xc000009au;
    uint32_t count=0;
    for(uint32_t done=0;done<p[4];) {
        uint32_t physical,n=contiguous_bytes(s,p[3]+done,p[4]-done,&physical);
        if(!n || count==pages) { ndis_nt_host_free(r,list);return fault(s,"nt-dma-sg-foreign"); }
        uint32_t element[4]={physical,0,n,0};
        if(!wr(s,list+8u+count*16u,element,16)) return fault(s,"nt-dma-sg");
        count++;done+=n;
    }
    uint32_t head[2]={count,0};
    if(!wr(s,list,head,8)) return fault(s,"nt-dma-sg");
    s->sg[slot].address=list;s->sg[slot].adapter=p[0];s->sg[slot].live=true;
    s->dma_call[c]=(struct ndis_nt_dma_call){p[0],list,2,true};
    uint32_t args[4]={p[1],irp,list,p[6]};
    return loop_call(s,arguments,c+1,p[5],4,args);
}
static uint64_t put_scatter_gather(struct ndis_nt_services *s,const uint32_t *a)
{
    if(dma_index(s,a[0])<0) return fault(s,"nt-dma-adapter");
    for(unsigned k=0;k<NDIS_NT_OBJECTS;k++) if(s->sg[k].live && s->sg[k].address==a[1] && s->sg[k].adapter==a[0]) {
        ndis_nt_host_free(s->runtime,a[1]);s->sg[k].live=false;return 0;
    }
    return fault(s,"nt-dma-sg-foreign");
}
/* ---- fx-ndis round 23: RtlQueryRegistryValues ----------------------------
 * ReactOS 0.4.15 sdk/lib/rtl/registry.c (RtlQueryRegistryValues,
 * RtlpGetRegistryHandle, RtlpCallQueryRegistryRoutine,
 * RtlpQueryRegistryDirect). RelativeTo: RTL_REGISTRY_ABSOLUTE (0),
 * RTL_REGISTRY_SERVICES (1) or RTL_REGISTRY_HANDLE (0x40000000; Path is a key
 * handle); RTL_REGISTRY_OPTIONAL (0x80000000) is ignored as ReactOS does.
 * CONTROL, WINDOWS_NT, DEVICEMAP and USER name keys outside the host's view
 * (STATUS_OBJECT_NAME_NOT_FOUND, as for any other key it does not hold).
 * The table is walked entry by entry: DIRECT entries are written into the
 * driver's EntryContext by the kernel; QueryRoutine entries are called in
 * the driver's context through the callback loop (one call per value, per
 * REG_MULTI_SZ string unless NOEXPAND, once with REG_NONE for NOVALUE), the
 * name and data in a pool block released when the routine returns.
 * REG_EXPAND_SZ containing '%' is passed as REG_SZ with its text unchanged:
 * the kernel has no environment block, so every variable is unknown and
 * RtlExpandEnvironmentStrings_U leaves it as written. RTL_QUERY_REGISTRY_
 * DELETE leaves the value (the installed package's values are read-only;
 * no pack driver sets it). */
#define RTLQ_SUBKEY 0x01u
#define RTLQ_TOPKEY 0x02u
#define RTLQ_REQUIRED 0x04u
#define RTLQ_NOVALUE 0x08u
#define RTLQ_NOEXPAND 0x10u
#define RTLQ_DIRECT 0x20u
/* A value: the store's (ANSI; its NT form UTF-16) or a default in the
 * driver's memory (already in NT form). */
struct qvalue { bool user;uint32_t type,address,bytes;struct ndp_value_view v; };
static bool q_wide(uint32_t type) { return type==NDP_STRING || type==NDP_EXPAND_STRING || type==NDP_MULTI_STRING; }
static uint32_t q_bytes(const struct qvalue *q) { return q->user?q->bytes:nt_value_bytes(&q->v); }
static int q_unit(struct ndis_nt_services *s,const struct qvalue *q,uint32_t index,uint16_t *unit)
{
    if(!q->user) { *unit=q->v.data[index];return 1; }
    return rd(s,q->address+index*2,unit,2);
}
static int q_copy(struct ndis_nt_services *s,const struct qvalue *q,uint32_t offset,uint32_t n,uint32_t dest)
{
    if(q->user) {
        uint8_t chunk[128];
        for(uint32_t done=0;done<n;) {
            uint32_t m=n-done>sizeof(chunk)?(uint32_t)sizeof(chunk):n-done;
            if(!rd(s,q->address+offset+done,chunk,m) || !wr(s,dest+done,chunk,m)) return 0;
            done+=m;
        }
        return 1;
    }
    struct ndp_value_view v=q->v;uint32_t skip=q_wide(v.type)?offset/2:offset;
    v.data+=skip;v.bytes-=skip;return nt_value_write(s,dest,&v,n);
}
/* The next piece of q from unit *at (0 the first; UINT32_MAX none left):
 * the whole value, or one REG_MULTI_SZ string with its terminator (REG_SZ).
 * 1 a piece, 0 none, -1 unreadable driver memory. */
static int q_piece(struct ndis_nt_services *s,const struct qvalue *q,bool expand,uint32_t *at,
                   uint32_t *offset,uint32_t *bytes,uint32_t *type)
{
    if(*at==UINT32_MAX) return 0;
    if(!expand || q->type!=NDP_MULTI_STRING) {
        if(*at) return 0;
        *offset=0;*bytes=q_bytes(q);*type=q->type;*at=UINT32_MAX;
        if(expand && q->type==NDP_EXPAND_STRING && *bytes>=2) {
            for(uint32_t i=0;i+1<*bytes/2;i++) { uint16_t u;if(!q_unit(s,q,i,&u)) return -1;if(u=='%') { *type=NDP_STRING;break; } }
        }
        return 1;
    }
    uint32_t units=q_bytes(q)/2,end=units>=2?units-2:0,k=*at;
    if(k>=end) { *at=UINT32_MAX;return 0; }
    for(;;k++) { uint16_t u;if(k>=units) break;if(!q_unit(s,q,k,&u)) return -1;if(!u) { k++;break; } }
    *offset=*at*2;*bytes=(k-*at)*2;*type=NDP_STRING;*at=k;return 1;
}
/* RtlpQueryRegistryDirect into EntryContext; the NTSTATUS or a fault. */
static uint32_t q_direct(struct ndis_nt_services *s,const struct qvalue *q,uint32_t offset,uint32_t bytes,uint32_t type,
                         uint32_t context,bool *faulted)
{
    struct ndis_nt_runtime *r=s->runtime;*faulted=true;
    if(q_wide(type)) {
        struct ndis_nt_string out;uint16_t actual=bytes>0xffffu?0xffffu:(uint16_t)bytes;
        if(!rd(s,context,&out,8)) return 0;
        if(!out.buffer) {
            out.buffer=ndis_nt_pool(r,1,actual?actual:2,0x52747152u);          /* 'RqtR' (PagedPool; the driver frees it) */
            if(!ndis_host_live(r->host)) return 0;
            *faulted=false;
            if(!out.buffer) return 0xc0000017u;                              /* STATUS_NO_MEMORY */
            out.maximum=actual;
        } else if(actual>out.maximum) { *faulted=false;return NT_BUFFER_TOO_SMALL; }
        if(!q_copy(s,q,offset,actual,out.buffer)) return 0;
        out.length=(uint16_t)(actual>=2?actual-2:0);
        if(!wr(s,context,&out,8)) return 0;
        *faulted=false;return 0;
    }
    if(bytes<=4) { *faulted=false;return !bytes || q_copy(s,q,offset,bytes,context)?0:(*faulted=true,0); }
    int32_t length;
    if(!rd(s,context,&length,4)) return 0;
    *faulted=false;
    if(length<0) {
        if((uint32_t)-(int64_t)length<bytes) return NT_BUFFER_TOO_SMALL;
        if(!q_copy(s,q,offset,bytes,context)) *faulted=true;
        return 0;
    }
    if(type!=NDP_BINARY) {
        if((uint32_t)length<8u+bytes || (uint32_t)length<bytes) return NT_BUFFER_TOO_SMALL;
        uint32_t head[2]={bytes,type};
        if(!wr(s,context,head,8) || !q_copy(s,q,offset,bytes,context+8)) *faulted=true;
        return 0;
    }
    if(!q_copy(s,q,offset,bytes,context)) *faulted=true;
    return 0;
}
/* The entry's value: found (store) or its default; 0 when the entry gives
 * no value (*status then the entry's result). */
struct qentry { uint32_t routine,flags,name,context,default_type,default_data,default_length; };
static int q_value(struct ndis_nt_services *s,const struct qentry *e,bool found,const struct ndp_value_view *v,
                   struct qvalue *q,uint32_t *status)
{
    *status=0;
    if(found && v->type!=NDP_NONE && (v->bytes || v->type!=e->default_type)) {
        *q=(struct qvalue){.user=false,.type=v->type,.v=*v};return 1;
    }
    if(e->default_type==NDP_NONE) { *status=(e->flags&RTLQ_REQUIRED)?NT_NAME_NOT_FOUND:0;return 0; }
    uint32_t length=e->default_length;
    if(!length && q_wide(e->default_type)) {
        uint32_t i=0;uint16_t u=1,prev=1;
        for(;i<NDP_VALUE_MAX/2;i++) {
            if(!rd(s,e->default_data+i*2,&u,2)) return -1;
            if(!u && (e->default_type!=NDP_MULTI_STRING || !prev || !i)) break;
            prev=u;
        }
        length=(i+1)*2;
    }
    *q=(struct qvalue){.user=true,.type=e->default_type,.address=e->default_data,.bytes=length};return 1;
}
static int query_index(struct ndis_nt_services *s,uint32_t identity)
{ return identity>=1 && identity<=NDIS_NT_QUERIES && s->query[identity-1].live?(int)identity-1:-1; }
static uint64_t query_finish(struct ndis_nt_services *s,unsigned q,uint32_t status)
{ s->query[q].live=false;return status; }
/* The next call of the routine for piece (offset, bytes, type) of value
 * `name` (ANSI) or the driver's own name pointer. */
static uint64_t query_call(struct ndis_nt_services *s,unsigned qi,uint32_t arguments,const struct qentry *e,
                           const struct qvalue *q,const char *name,uint32_t offset,uint32_t bytes,uint32_t type)
{
    struct ndis_nt_runtime *r=s->runtime;
    uint32_t name_bytes=name?(uint32_t)strlen(name)*2+2:0,data_at=(name_bytes+7u)&~7u;
    uint32_t block=ndis_nt_host_pool(r,data_at+bytes+2,0x51747152u);       /* 'RqtQ' */
    if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
    if(!block) return query_finish(s,qi,0xc0000017u);
    if(name && (!name_write(s,block,name,name_bytes-2) || !wr(s,block+name_bytes-2,&(uint16_t){0},2))) return fault(s,"nt-query-call");
    if(bytes && !q_copy(s,q,offset,bytes,block+data_at)) return fault(s,"nt-query-call");
    s->query[qi].scratch=block;s->query[qi].call=true;
    uint32_t args[6]={name?block:e->name,type,bytes?block+data_at:0,bytes,s->query[qi].context,e->context};
    return loop_call(s,arguments,qi+1,e->routine,6,args);
}
/* Run the table from the saved position until a routine call or the end. */
static uint64_t query_run(struct ndis_nt_services *s,unsigned qi,uint32_t arguments,uint32_t resumed)
{
    struct ndis_nt_runtime *r=s->runtime;
    for(unsigned steps=0;steps<4096;steps++) {
        uint32_t at=s->query[qi].table+s->query[qi].entry*28u,raw[7];
        if(!rd(s,at,raw,28)) return fault(s,"nt-query-table");
        struct qentry e={raw[0],raw[1],raw[2],raw[3],raw[4],raw[5],raw[6]};
        if(!e.routine && !(e.flags&(RTLQ_SUBKEY|RTLQ_DIRECT))) return query_finish(s,qi,resumed);
        uint32_t status=resumed;resumed=0;
        if(!s->query[qi].started) {
            s->query[qi].started=true;s->query[qi].value=0;s->query[qi].piece=0;s->query[qi].direct=e.context;
            if((e.flags&RTLQ_DIRECT) && (!e.name || (e.flags&RTLQ_SUBKEY) || e.routine)) return query_finish(s,qi,NDIS_NT_INVALID);
            if(e.flags&(RTLQ_TOPKEY|RTLQ_SUBKEY)) memcpy(s->query[qi].current,s->query[qi].top,sizeof(s->query[qi].top));
            if(e.flags&RTLQ_SUBKEY) {
                if(!e.name) return query_finish(s,qi,NDIS_NT_INVALID);
                uint16_t text[256];char ansi[256],path[128];size_t produced,required,units=0;
                for(;units<255;units++) { if(!rd(s,e.name+units*2,&text[units],2)) return fault(s,"nt-query-name");if(!text[units]) break; }
                bool ok=units<255 && ciuki_ansi_from_utf16(ciuki_system_ansi_page(),text,units,ansi,sizeof(ansi)-1,&produced,&required)==CIUKI_ANSI_OK;
                if(ok) ansi[produced]=0;
                status=ok?key_resolve(s,s->query[qi].top,ansi,true,path):NT_NAME_NOT_FOUND;
                if(!status && !key_exists(s,path)) status=NT_NAME_NOT_FOUND;
                if(status) return query_finish(s,qi,status);
                memcpy(s->query[qi].current,path,sizeof(path));
                if(!e.routine) { s->query[qi].entry++;s->query[qi].started=false;continue; }
                s->query[qi].enumerate=true;
            } else s->query[qi].enumerate=!e.name && !(e.flags&RTLQ_NOVALUE);
            if(!e.name && (e.flags&RTLQ_NOVALUE) && !(e.flags&RTLQ_SUBKEY)) {
                uint32_t args[6]={0,NDP_NONE,0,0,s->query[qi].context,e.context};
                s->query[qi].call=true;s->query[qi].scratch=0;s->query[qi].piece=UINT32_MAX;s->query[qi].novalue=true;
                return loop_call(s,arguments,qi+1,e.routine,6,args);
            }
        } else {
            /* A routine returned `status` for the current piece. */
            if(s->query[qi].novalue) {
                s->query[qi].novalue=false;
                if((int32_t)status<0) return query_finish(s,qi,status);
                s->query[qi].entry++;s->query[qi].started=false;continue;
            }
        }
        /* The entry's value (named) or the enumeration's current value. */
        struct ndp_value_view v;bool found;char name[NDIS_CONFIG_NAME];
        if(s->query[qi].enumerate) {
            found=value_enumerate(s,s->query[qi].current,s->query[qi].value,&v);
            if(!found) {
                if(!s->query[qi].value && (e.flags&RTLQ_REQUIRED)) return query_finish(s,qi,NT_NAME_NOT_FOUND);
                s->query[qi].entry++;s->query[qi].started=false;continue;
            }
        } else {
            uint16_t text[256];size_t produced,required,units=0;
            for(;units<255;units++) { if(!rd(s,e.name+units*2,&text[units],2)) return fault(s,"nt-query-name");if(!text[units]) break; }
            found=units<255 && ciuki_ansi_from_utf16(ciuki_system_ansi_page(),text,units,name,sizeof(name)-1,&produced,&required)==CIUKI_ANSI_OK &&
                  (name[produced]=0,value_find(s,s->query[qi].current,name,&v));
        }
        struct qvalue q;uint32_t entry_status;
        int has=q_value(s,&e,found,&v,&q,&entry_status);
        if(has<0) return fault(s,"nt-query-default");
        const bool expand=!(e.flags&RTLQ_NOEXPAND);
        /* A routine's result: REG_MULTI_SZ strings normalise BUFFER_TOO_SMALL
         * to success; any failure ends the query (RtlpCallQueryRegistryRoutine). */
        if(has && q.type==NDP_MULTI_STRING && expand && status==NT_BUFFER_TOO_SMALL) status=0;
        if((int32_t)status<0) return query_finish(s,qi,status);
        if(has) {
            for(;;) {
                uint32_t offset,bytes,type;
                int piece=q_piece(s,&q,expand,&s->query[qi].piece,&offset,&bytes,&type);
                if(piece<0) return fault(s,"nt-query-value");
                if(!piece) break;
                if(e.flags&RTLQ_DIRECT) {
                    bool faulted;uint32_t st=q_direct(s,&q,offset,bytes,type,s->query[qi].direct,&faulted);
                    if(faulted) return fault(s,"nt-query-direct");
                    if(q.type==NDP_MULTI_STRING && expand) { s->query[qi].direct+=8;if(st==NT_BUFFER_TOO_SMALL) st=0; }
                    if(st) return query_finish(s,qi,st);
                    continue;
                }
                /* The found value's own name, or the entry's pointer (a default). */
                return query_call(s,qi,arguments,&e,&q,q.user?0:q.v.name,offset,bytes,type);
            }
        } else if(entry_status) return query_finish(s,qi,entry_status);
        s->query[qi].piece=0;
        if(s->query[qi].enumerate) { s->query[qi].value++;continue; }
        s->query[qi].entry++;s->query[qi].started=false;
    }
    (void)r;return fault(s,"nt-query-steps");
}
static uint64_t rtl_query_registry(struct ndis_nt_services *s,const uint32_t *a,uint32_t arguments)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(a[0]==1) {
        int qi=query_index(s,a[2]);
        if(qi<0 || !s->query[qi].call) return fault(s,"nt-query-state");
        s->query[qi].call=false;
        if(s->query[qi].scratch) { ndis_nt_host_free(r,s->query[qi].scratch);s->query[qi].scratch=0; }
        return query_run(s,(unsigned)qi,arguments,a[1]);
    }
    if(a[0]!=0) return fault(s,"nt-query-phase");
    uint32_t p[5];
    if(r->host->irql || !rd(s,arguments+NATIVE_LOOP_STACK,p,20)) return fault(s,"nt-query-arguments");
    unsigned qi=0;while(qi<NDIS_NT_QUERIES && s->query[qi].live) qi++;
    if(qi==NDIS_NT_QUERIES) return 0xc000009au;
    uint32_t relative=p[0]&~0x80000000u,status=0;char top[128];
    if(relative&0x40000000u) {
        int k=key_index(s,p[1]);
        if(k<0) return 0xc0000008u;
        memcpy(top,s->key[k].path,sizeof(top));
    } else {
        if(relative>5) return NDIS_NT_INVALID;
        if(relative>1) return NT_NAME_NOT_FOUND;
        uint16_t text[256];char ansi[320];size_t produced,required,units=0;
        for(;units<255;units++) { if(!rd(s,p[1]+units*2,&text[units],2)) return fault(s,"nt-query-path");if(!text[units]) break; }
        if(units==255) return NT_NAME_NOT_FOUND;
        size_t prefix=0;
        if(relative==1) { memcpy(ansi,service_root,sizeof(service_root)-1);prefix=sizeof(service_root)-1;ansi[prefix++]='\\'; }
        bool ok=ciuki_ansi_from_utf16(ciuki_system_ansi_page(),text,units,ansi+prefix,sizeof(ansi)-1-prefix,&produced,&required)==CIUKI_ANSI_OK;
        if(ok) ansi[prefix+produced]=0;
        status=ok?key_resolve(s,0,ansi,true,top):NT_NAME_NOT_FOUND;
        if(!status && !key_exists(s,top)) status=NT_NAME_NOT_FOUND;
        if(status) return status;
    }
    memset(&s->query[qi],0,sizeof(s->query[qi]));
    memcpy(s->query[qi].top,top,sizeof(top));memcpy(s->query[qi].current,top,sizeof(top));
    s->query[qi].table=p[2];s->query[qi].context=p[3];s->query[qi].live=true;
    return query_run(s,qi,arguments,0);
}
/* ---- fx-ndis round 23: nvnetbus.sys's group -------------------------------
 * ReactOS 0.4.15 ntoskrnl/io/iomgr/device.c (IoCreateDevice, IoDeleteDevice,
 * IoAttachDeviceToDeviceStack, IoDetachDevice, IoGetAttachedDevice(Reference)),
 * io/iomgr/deviface.c (IoRegisterDeviceInterface, IoSetDeviceInterfaceState),
 * io/pnpmgr/pnpmgr.c (IoInvalidateDeviceRelations), po/power.c (PoCallDriver,
 * PoRequestPowerIrp, PopRequestPowerIrpCompletion), mm/ARM3/mdlsup.c
 * (MmProbeAndLockPages, MmUnlockPages); x86 layouts from sdk/include/xdk/
 * iotypes.h (DEVICE_OBJECT 0xB8, DRIVER_OBJECT 0xA8, DEVOBJ_EXTENSION 0x2C). */
int ndis_nt_driver_object(struct ndis_nt_services *s,uint32_t address)
{
    if(!s || !s->runtime || !address) return 0;
    for(unsigned i=0;i<NDIS_NT_DRIVERS;i++) if(s->driver[i]==address) return 1;
    for(unsigned i=0;i<NDIS_NT_DRIVERS;i++) if(!s->driver[i]) { s->driver[i]=address;return 1; }
    return 0;
}
static bool driver_known(struct ndis_nt_services *s,uint32_t driver)
{ for(unsigned i=0;i<NDIS_NT_DRIVERS;i++) if(driver && s->driver[i]==driver) return true;return false; }
/* A device object the host knows: a driver's, the PCI PDO, NDIS's FDO. */
static bool device_known(struct ndis_nt_services *s,uint32_t device)
{ return device && (device_index(s,device)>=0 || device==s->runtime->device_pdo || device==s->runtime->device_fdo); }
/* IoGetAttachedDevice: the top of the stack above device (bounded walk). */
static uint32_t attached_top(struct ndis_nt_services *s,uint32_t device)
{
    for(unsigned depth=0;depth<NDIS_NT_DEVICES+2;depth++) {
        uint32_t above=0;
        if(!device_known(s,device) || !rd(s,device+0x10,&above,4)) return 0;
        if(!above) return device;
        device=above;
    }
    return 0;
}
/* IoCreateDevice(DriverObject, DeviceExtensionSize, DeviceName, DeviceType,
 * DeviceCharacteristics, Exclusive, DeviceObject): one host-pool block with
 * the DEVICE_OBJECT, its zeroed extension (8-byte aligned) and the
 * DEVOBJ_EXTENSION; Flags DO_DEVICE_INITIALIZING, DO_EXCLUSIVE and
 * DO_DEVICE_HAS_NAME as asked; StackSize 1; DeviceLock a signalled
 * synchronization event; the device heads its driver's DeviceObject list.
 * The name is not entered in an object namespace (the host has none; no
 * other driver could open it). PASSIVE_LEVEL. */
/* Round 31: the body, shared with NdisMRegisterDevice (a[] is IoCreateDevice's
 * argument list; a[6] unused): the new device in *out, or the status. */
static uint64_t device_create(struct ndis_nt_services *s,const uint32_t *a,uint32_t *out)
{
    struct ndis_nt_runtime *r=s->runtime;
    unsigned slot=0;while(slot<NDIS_NT_DEVICES && s->device[slot].live) slot++;
    if(a[1]>0x7fff0000u || slot==NDIS_NT_DEVICES) return 0xc000009au;
    uint32_t extension=(a[1]+7u)&~7u,bytes=NDIS_NT_DEVICE_OBJECT+extension+NDIS_NT_DEVOBJ_EXTENSION;
    uint32_t device=ndis_nt_host_pool(r,bytes,0x76654469u);                 /* 'iDev' */
    if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
    if(!device) return 0xc000009au;
    uint8_t zero[64]={0};
    for(uint32_t at=0;at<bytes;at+=64) if(!wr(s,device+at,zero,bytes-at>64?64:bytes-at)) return fault(s,"nt-device-object");
    uint32_t head=0;
    if(!rd(s,a[0]+4,&head,4)) return fault(s,"nt-device-driver");
    uint8_t object[NDIS_NT_DEVICE_OBJECT]={0};
    pe_put16(object,3);pe_put16(object+2,(uint16_t)(NDIS_NT_DEVICE_OBJECT+a[1]));pe_put32(object+8,a[0]);pe_put32(object+0xc,head);
    pe_put32(object+0x1c,0x80u|((a[5]&0xffu)?0x08u:0)|(a[2]?0x40u:0));pe_put32(object+0x20,a[4]);
    pe_put32(object+0x28,a[1]?device+NDIS_NT_DEVICE_OBJECT:0);pe_put32(object+0x2c,a[3]);object[0x30]=1;
    object[0x9c]=1;object[0x9e]=4;pe_put32(object+0xa0,1);pe_put32(object+0xa4,device+0xa4);pe_put32(object+0xa8,device+0xa4);
    const uint32_t devobj=device+NDIS_NT_DEVICE_OBJECT+extension;pe_put32(object+0xb0,devobj);
    uint8_t ext[NDIS_NT_DEVOBJ_EXTENSION]={0};pe_put16(ext,13);pe_put16(ext+2,NDIS_NT_DEVOBJ_EXTENSION);pe_put32(ext+4,device);
    if(!wr(s,device,object,sizeof(object)) || !wr(s,devobj,ext,sizeof(ext)) || !wr(s,a[0]+4,&device,4)) return fault(s,"nt-device-object");
    s->device[slot]=(struct ndis_nt_device){.address=device,.driver=a[0],.power={1,1},.live=true};
    *out=device;return 0;
}
static uint64_t io_create_device(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(r->host->irql || !driver_known(s,a[0]) || !a[6]) return fault(s,"nt-device-create");
    if(!wr(s,a[6],&(uint32_t){0},4)) return fault(s,"nt-device-output");
    uint32_t device=0;uint64_t status=device_create(s,a,&device);
    if(status) return status;
    return wr(s,a[6],&device,4)?0:fault(s,"nt-device-output");
}
/* The device leaves its driver's list and its block is freed (at once, or
 * when the last ObDereferenceObject drops ReferenceCount to 0). */
static int device_free(struct ndis_nt_services *s,int d)
{
    const uint32_t device=s->device[d].address,driver=s->device[d].driver;
    uint32_t at=driver+4,next=0,cur=0;
    if(!rd(s,device+0xc,&next,4)) return 0;
    for(unsigned depth=0;depth<NDIS_NT_DEVICES+1;depth++) {
        if(!rd(s,at,&cur,4)) return 0;
        if(!cur) break;
        if(cur==device) { if(!wr(s,at,&next,4)) return 0;break; }
        at=cur+0xc;
    }
    for(unsigned i=0;i<NDIS_NT_INTERFACES;i++) if(s->interface[i].live && s->interface[i].pdo==device) {
        ndis_nt_host_free(s->runtime,s->interface[i].link);s->interface[i].live=false;
    }
    s->device[d].live=false;ndis_nt_host_free(s->runtime,device);return 1;
}
static uint64_t io_delete_device(struct ndis_nt_services *s,uint32_t device)
{
    int d=device_index(s,device);uint32_t references=0;
    if(d<0 || s->device[d].delete_pending || s->runtime->host->irql || !rd(s,device+4,&references,4)) return fault(s,"nt-device-delete");
    if(references) { s->device[d].delete_pending=true;return 0; }
    return device_free(s,d)?0:fault(s,"nt-device-delete");
}
/* IoAttachDeviceToDeviceStack(SourceDevice, TargetDevice): Source goes on
 * top of Target's stack; its StackSize one more than the device below,
 * AlignmentRequirement and SectorSize inherited, DEVOBJ_EXTENSION AttachedTo
 * set; the device below returned (NULL when it is being deleted). */
static uint64_t io_attach_device(struct ndis_nt_services *s,uint32_t source,uint32_t target)
{
    int d=device_index(s,source);uint32_t above=0;
    if(d<0 || !device_known(s,target) || !rd(s,source+0x10,&above,4) || above) return fault(s,"nt-device-attach");
    uint32_t top=attached_top(s,target);
    if(!top || top==source) return fault(s,"nt-device-attach");
    int t=device_index(s,top);
    if(t>=0 && s->device[t].delete_pending) return 0;
    uint8_t below[NDIS_NT_DEVICE_OBJECT];uint32_t devobj=0;
    if(!rd(s,top,below,sizeof(below)) || !rd(s,source+0xb0,&devobj,4)) return fault(s,"nt-device-attach");
    uint8_t size=(uint8_t)(below[0x30]+1u);
    if(!wr(s,top+0x10,&source,4) || !wr(s,source+0x30,&size,1) || !wr(s,source+0x5c,below+0x5c,4) ||
       !wr(s,source+0xac,below+0xac,2) || (devobj && !wr(s,devobj+0x18,&top,4))) return fault(s,"nt-device-attach");
    return top;
}
static uint64_t io_detach_device(struct ndis_nt_services *s,uint32_t target)
{
    uint32_t above=0,devobj=0,zero=0;
    if(!device_known(s,target) || !rd(s,target+0x10,&above,4) || !above || device_index(s,above)<0 ||
       !rd(s,above+0xb0,&devobj,4)) return fault(s,"nt-device-detach");
    if(!wr(s,target+0x10,&zero,4) || (devobj && !wr(s,devobj+0x18,&zero,4))) return fault(s,"nt-device-detach");
    return 0;
}
/* ReferenceCount (DEVICE_OBJECT +4) of a known device: ObfReferenceObject /
 * ObfDereferenceObject and IoGetAttachedDeviceReference; 1 handled, 0 not a
 * device, -1 a fault. */
static int device_reference(struct ndis_nt_services *s,uint32_t device,bool add,uint32_t *count)
{
    if(!device_known(s,device)) return 0;
    uint32_t references;
    if(!rd(s,device+4,&references,4) || (add && references==UINT32_MAX) || (!add && !references)) return -1;
    references=add?references+1:references-1;
    if(!wr(s,device+4,&references,4)) return -1;
    int d=device_index(s,device);
    if(!references && d>=0 && s->device[d].delete_pending && !device_free(s,d)) return -1;
    *count=references;return 1;
}
/* fx-ndis round 32 (agent G): nt_services.h ndis_nt_driver_devices /
 * _forget / ndis_nt_pending_operations. */
unsigned ndis_nt_driver_devices(struct ndis_nt_services *s,uint32_t driver,bool busy)
{
    unsigned count=0;
    if(!s || !driver) return 0;
    for(unsigned i=0;i<NDIS_NT_DEVICES;i++) {
        if(!s->device[i].live || s->device[i].driver!=driver) continue;
        uint32_t references=0,above=0;
        /* An unreadable record counts as busy: the image is not released under it. */
        if(busy && s->runtime && rd(s,s->device[i].address+4,&references,4) && rd(s,s->device[i].address+0x10,&above,4) &&
           !references && !above) continue;
        count++;
    }
    return count;
}
int ndis_nt_driver_forget(struct ndis_nt_services *s,uint32_t driver)
{
    if(!s || !driver || ndis_nt_driver_devices(s,driver,false)) return 0;
    for(unsigned i=0;i<NDIS_NT_DRIVERS;i++) if(s->driver[i]==driver) s->driver[i]=0;
    return 1;
}
int ndis_nt_pending_operations(struct ndis_nt_services *s,uint32_t base,uint32_t bytes,const char **what,uint32_t *address)
{
    if(!s || !s->runtime || !what || !address) return 0;
    const int kind=ndis_nt_pending_in(s->runtime,base,bytes,what,address);
    if(kind) return kind;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->pnp[i].live && s->pnp[i].callback>=base && s->pnp[i].callback-base<bytes) {
        *what="PnP notification";*address=s->pnp[i].callback;return 2;
    }
    return 0;
}
static uint64_t io_attached_reference(struct ndis_nt_services *s,uint32_t device)
{
    uint32_t top=attached_top(s,device),count;
    if(!top || device_reference(s,top,true,&count)!=1) return fault(s,"nt-device-reference");
    return top;
}
/* IoRegisterDeviceInterface(PhysicalDeviceObject, InterfaceClassGuid,
 * ReferenceString, SymbolicLinkName): a PDO (DO_BUS_ENUMERATED_DEVICE) or
 * STATUS_INVALID_DEVICE_REQUEST; the symbolic link name
 * "\??\<instance path with '#'>#{guid}[\reference]" in pool (the caller
 * frees it with RtlFreeUnicodeString); registering again returns the same
 * name. The interface starts disabled. No other driver of the host can open
 * it; its state is kept for the PnP model.
 * fx-ndis round 24 (lead decision 4): the instance part is the device
 * instance id the Windows NT PnP manager gives a PCI function, whose bus
 * driver reports no UniqueID: ReactOS 0.4.15 ntoskrnl/io/pnpmgr/devaction.c
 * IopCreateDeviceInstancePath prepends the parent's ParentIdPrefix and '&'
 * to the bus driver's BusQueryInstanceID; pnpmgr.c IopGetParentIdPrefix
 * makes the prefix "%lx&%lx" of the parent devnode's Level and
 * RtlComputeCrc32(0, its UTF-16 instance path) (sdk/lib/rtl/crc32.c); the
 * PCI bus driver's instance id is "%02X" of (device << 3 | function), then
 * the same for every bridge up to the root bus (drivers/bus/pcix/pci/id.c
 * PciQueryId). */
uint32_t ndis_nt_pnp_crc32(const char *text)
{
    uint32_t crc=~0u;
    for(;*text;text++) for(unsigned half=0;half<2;half++) {
        crc^=half?0u:(uint8_t)*text;                       /* UTF-16LE: the unit, then its zero high byte */
        for(unsigned bit=0;bit<8;bit++) crc=(crc>>1)^(0xedb88320u&(0u-(crc&1u)));
    }
    return ~crc;
}
static void tx_lx(struct nt_text *t,uint32_t value)
{ unsigned digits=1;while(digits<8 && value>>(digits*4)) digits++;char c[9];
  for(unsigned i=0;i<digits;i++) { unsigned d=(value>>((digits-1-i)*4))&15u;c[i]=(char)(d<10?'0'+d:'a'+d-10); }
  c[digits]=0;tx_s(t,c); }
static bool pnp_instance_id(struct ndis_nt_services *s,struct nt_text *t)
{
    if(s->isa) { tx_s(t,s->isa->instance);return t->at+1<t->cap; }
    char parent[160]="ACPI\\PNP0A03\\0",instance[40];uint8_t level=3;
    struct nt_text own={instance,sizeof(instance),0};instance[0]=0;
    tx_x(&own,(uint32_t)(s->pci_slot<<3|s->pci_function),2);
    if(s->pnp_instance && !s->pnp_instance(s->context,parent,sizeof(parent),&level,instance,sizeof(instance))) return false;
    parent[sizeof(parent)-1]=instance[sizeof(instance)-1]=0;
    tx_lx(t,level);tx_s(t,"&");tx_lx(t,ndis_nt_pnp_crc32(parent));tx_s(t,"&");tx_s(t,instance);
    return t->at+1<t->cap;
}
static unsigned guid_text(char *out,const uint8_t *g)
{
    static const char hex[]="0123456789abcdef";unsigned n=0;
    static const uint8_t order[16]={3,2,1,0,5,4,7,6,8,9,10,11,12,13,14,15};
    out[n++]='{';
    for(unsigned i=0;i<16;i++) {
        if(i==4 || i==6 || i==8 || i==10) out[n++]='-';
        out[n++]=hex[g[order[i]]>>4];out[n++]=hex[g[order[i]]&15];
    }
    out[n++]='}';out[n]=0;return n;
}
static uint64_t io_register_interface(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_runtime *r=s->runtime;
    uint8_t guid[16];uint32_t flags=0;
    if(r->host->irql || !device_known(s,a[0]) || !rd(s,a[1],guid,16) || !rd(s,a[0]+0x1c,&flags,4) || !a[3])
        return fault(s,"nt-interface-arguments");
    if(!(flags&0x1000u)) return 0xc0000010u;                                 /* STATUS_INVALID_DEVICE_REQUEST */
    char text[192];struct nt_text t={text,sizeof(text),0};text[0]=0;
    if(s->isa) {
        tx_s(&t,"\\??\\");
        const char *id=s->isa->device_id;size_t n=strlen(id);
        if(s->isa->origin==NDIS_ISA_ROOT) { while(n && id[n-1]!='\\') n--;if(n) n--; }
        for(size_t i=0;i<n;i++) { char c[2]={id[i]=='\\'?'#':id[i],0};tx_s(&t,c); }
    } else {
        uint8_t config[0x30]={0};
        if(s->pci) (void)s->pci(s->context,false,0,config,sizeof(config));
        tx_s(&t,"\\??\\PCI#VEN_");tx_x(&t,pe_u16(config),4);tx_s(&t,"&DEV_");tx_x(&t,pe_u16(config+2),4);
        tx_s(&t,"&SUBSYS_");tx_x(&t,pe_u32(config+0x2c),8);tx_s(&t,"&REV_");tx_x(&t,config[8],2);
    }
    tx_s(&t,"#");if(!pnp_instance_id(s,&t)) return 0xc000009au;tx_s(&t,"#");
    char g[40];guid_text(g,guid);tx_s(&t,g);
    if(a[2]) {
        struct ndis_nt_string ref;uint16_t units[64];
        if(!rd(s,a[2],&ref,8) || (ref.length&1) || ref.length>sizeof(units) || (ref.length && !rd(s,ref.buffer,units,ref.length)))
            return fault(s,"nt-interface-reference");
        if(ref.length) {
            tx_s(&t,"\\");
            for(unsigned i=0;i<ref.length/2u;i++) { char c[2]={(char)crt_char_of(units[i]),0};tx_s(&t,c); }
        }
    }
    uint16_t length=(uint16_t)(t.at*2);
    for(unsigned i=0;i<NDIS_NT_INTERFACES;i++) if(s->interface[i].live && s->interface[i].pdo==a[0]) {
        struct ndis_nt_string old;uint16_t probe[192];
        if(!rd(s,s->interface[i].link,&old,8) || old.length!=length || !rd(s,old.buffer,probe,length)) continue;
        bool same=true;for(unsigned k=0;k<t.at;k++) same=same && probe[k]==(uint8_t)text[k];
        if(!same) continue;
        uint32_t copy=ndis_nt_pool(r,1,length+2u,0x6b6e694cu);              /* 'Link' */
        if(!copy) return 0xc000009au;
        struct ndis_nt_string out={length,(uint16_t)(length+2u),copy};
        if(!name_write(s,copy,text,length) || !wr(s,copy+length,&(uint16_t){0},2) || !wr(s,a[3],&out,8)) return fault(s,"nt-interface-output");
        return 0;
    }
    unsigned slot=0;while(slot<NDIS_NT_INTERFACES && s->interface[slot].live) slot++;
    uint32_t record=slot<NDIS_NT_INTERFACES?ndis_nt_host_pool(r,8u+length+2u,0x6b6e694cu):0,copy=ndis_nt_pool(r,1,length+2u,0x6b6e694cu);
    if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
    if(!record || !copy) { if(record) ndis_nt_host_free(r,record);if(copy) (void)ndis_nt_free(r,copy);return 0xc000009au; }
    struct ndis_nt_string kept={length,(uint16_t)(length+2u),record+8},out={length,(uint16_t)(length+2u),copy};
    if(!wr(s,record,&kept,8) || !name_write(s,record+8,text,length) || !wr(s,record+8+length,&(uint16_t){0},2) ||
       !name_write(s,copy,text,length) || !wr(s,copy+length,&(uint16_t){0},2) || !wr(s,a[3],&out,8)) return fault(s,"nt-interface-output");
    s->interface[slot].pdo=a[0];s->interface[slot].link=record;memcpy(s->interface[slot].guid,guid,16);
    s->interface[slot].live=true;s->interface[slot].enabled=false;
    return 0;
}
/* IoSetDeviceInterfaceState(SymbolicLinkName, Enable): the interface named
 * (case-insensitive) changes state; STATUS_OBJECT_NAME_NOT_FOUND for none. */
static uint64_t io_interface_state(struct ndis_nt_services *s,const uint32_t *a)
{
    struct ndis_nt_string name;uint16_t text[192];
    if(s->runtime->host->irql || !rd(s,a[0],&name,8) || (name.length&1) || name.length>sizeof(text) ||
       (name.length && !rd(s,name.buffer,text,name.length))) return fault(s,"nt-interface-state");
    for(unsigned i=0;i<NDIS_NT_INTERFACES;i++) if(s->interface[i].live) {
        struct ndis_nt_string kept;uint16_t probe[192];
        if(!rd(s,s->interface[i].link,&kept,8) || kept.length!=name.length || !rd(s,kept.buffer,probe,kept.length)) continue;
        bool same=true;for(unsigned k=0;k<name.length/2u;k++) same=same && ndis_nt_upcase(probe[k])==ndis_nt_upcase(text[k]);
        if(!same) continue;
        s->interface[i].enabled=(a[1]&0xffu)!=0;return 0;
    }
    return NT_NAME_NOT_FOUND;
}
/* IoInvalidateDeviceRelations(DeviceObject, Type): the PnP manager queries
 * the relations again later (a request kept for the host's PnP model). */
static uint64_t io_invalidate_relations(struct ndis_nt_services *s,const uint32_t *a)
{
    if(!device_known(s,a[0]) || a[1]>6 || s->runtime->host->irql>2) return fault(s,"nt-relations");
    s->relations|=1u<<a[1];
    if(!a[1] && !s->relations_all) {                                    /* round 32 (agent H): BusRelations, by device */
        bool kept=false;
        for(unsigned i=0;i<s->relations_devices;i++) kept=kept || s->relations_device[i]==a[0];
        if(!kept && s->relations_devices<NDIS_NT_INVALIDATED) s->relations_device[s->relations_devices++]=a[0];
        else if(!kept) s->relations_all=true;
    }
    if(s->invalidate) s->invalidate(s->context,a[0],a[1]);
    return 0;
}
/* PoSetPowerState(DeviceObject, Type, State): the device's recorded state
 * of that type changes; the previous one is returned (Microsoft
 * PoSetPowerState; ReactOS 0.4.15 returns D0/S0 without recording). */
static uint64_t po_set_state(struct ndis_nt_services *s,const uint32_t *a)
{
    int d=device_index(s,a[0]),member=member_pdo_of(s,a[0]);
    if(a[1]>1 || s->runtime->host->irql>2 || (d<0 && member<0 && a[0]!=s->runtime->device_pdo && a[0]!=s->runtime->device_fdo))
        return fault(s,"nt-power-state");
    uint32_t *state=d>=0?&s->device[d].power[a[1]]:member>=0?&s->member_pdo[member].power[a[1]]:&s->pdo_power[a[1]];
    if(!*state) *state=1;
    uint32_t previous=*state;*state=a[2];return previous;
}
/* PoCallDriver(DeviceObject, Irp): IofCallDriver for an IRP_MJ_POWER IRP
 * (the next location's major must be power). */
static uint64_t po_call_driver(struct ndis_nt_services *s,const uint32_t *a,uint32_t arguments)
{
    if(a[0]!=0) return irp_loop(s,a,arguments);
    uint32_t p[2];uint8_t major;
    if(!rd(s,arguments+NATIVE_LOOP_STACK,p,8)) return fault(s,"nt-power-call");
    uint8_t head[NDIS_NT_IRP];
    if(built_index(s,p[1])<0 || !rd(s,p[1],head,NDIS_NT_IRP) || head[0x23]<2 ||
       !rd(s,pe_u32(head+0x60)-NDIS_NT_STACK_LOCATION,&major,1) || major!=0x16) return fault(s,"nt-power-call");
    return irp_send(s,p[0],p[1],arguments,false);
}
/* PoRequestPowerIrp(DeviceObject, MinorFunction, PowerState,
 * CompletionFunction, Context, Irp): QUERY_POWER, SET_POWER or WAIT_WAKE
 * (else STATUS_INVALID_PARAMETER_2); an IRP of the top device's StackSize+2
 * locations with STATUS_NOT_SUPPORTED, the record location (DeviceObject,
 * MinorFunction, PowerState, Context; DeviceObject the top) and the power
 * location (Type DevicePowerState and State, or WaitWake.PowerState), sent
 * to the top device; STATUS_PENDING. CompletionFunction runs when the top
 * driver's location completes, then the IRP is freed and the top device
 * dereferenced (irp_walk, power_release). */
static int power_release(struct ndis_nt_services *s,int b)
{
    uint32_t count;const uint32_t irp=s->built[b].address,top=s->built[b].power_top;
    s->built[b].live=false;s->built[b].power=false;
    if(!ndis_nt_free(s->runtime,irp)) return 0;
    return !top || device_reference(s,top,false,&count)==1;
}
static uint64_t po_request(struct ndis_nt_services *s,const uint32_t *a,uint32_t arguments)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(a[0]!=0) return irp_loop(s,a,arguments);
    uint32_t p[6],count;
    if(r->host->irql>2 || !rd(s,arguments+NATIVE_LOOP_STACK,p,24)) return fault(s,"nt-power-request");
    const uint8_t minor=(uint8_t)p[1];
    if(minor!=0 && minor!=2 && minor!=3) return 0xc00000f0u;                 /* STATUS_INVALID_PARAMETER_2 */
    if(p[3] && !ntimage_executable(r->host->image,p[3])) return fault(s,"nt-power-request-routine");
    uint32_t top=attached_top(s,p[0]);uint8_t size=0;
    if(!top || !rd(s,top+0x30,&size,1) || !size || size>6) return fault(s,"nt-power-request-device");
    unsigned b;uint32_t irp=irp_new(s,size+2u,&b);
    if(!ndis_host_live(r->host)) return NDIS_NT_CANCELLED;
    if(!irp) return 0xc000009au;
    if(device_reference(s,top,true,&count)!=1) return fault(s,"nt-power-request-device");
    const uint8_t n=size;
    uint32_t record_at=irp+NDIS_NT_IRP+n*NDIS_NT_STACK_LOCATION,power_at=record_at-NDIS_NT_STACK_LOCATION;
    uint8_t record[NDIS_NT_STACK_LOCATION]={0},power[NDIS_NT_STACK_LOCATION]={0};
    pe_put32(record+4,p[0]);pe_put32(record+8,minor);pe_put32(record+0xc,p[2]);pe_put32(record+0x10,p[4]);pe_put32(record+0x14,top);
    power[0]=0x16;power[1]=minor;power[3]=0xe0;pe_put32(power+0x20,p[3]);
    if(minor==0) pe_put32(power+4,p[2]);
    else { pe_put32(power+8,1);pe_put32(power+0xc,p[2]); }
    uint32_t status[2]={0xc00000bbu,0};uint8_t location=(uint8_t)(n+1u);
    if(!wr(s,record_at,record,sizeof(record)) || !wr(s,power_at,power,sizeof(power)) || !wr(s,irp+0x18,status,8) ||
       !wr(s,irp+0x23,&location,1) || !wr(s,irp+0x60,&record_at,4)) return fault(s,"nt-power-request-irp");
    s->built[b].power=true;s->built[b].power_routine=p[3];s->built[b].power_top=top;s->built[b].power_location=n;
    if(p[5] && !wr(s,p[5],&irp,4)) return fault(s,"nt-power-request-output");
    return irp_send(s,top,irp,arguments,true);
}
/* MmProbeAndLockPages(Mdl, AccessMode, Operation): the MDL's PFN array
 * filled for its pages and MDL_PAGES_LOCKED set. The pages must be the
 * host's pinned pool (already resident and locked); any other range raises
 * on Windows (STATUS_ACCESS_VIOLATION into the caller's __try) and is a
 * contained fault here, as the host dispatches no exception. Locking twice
 * is a bug check on Windows: a contained fault. MmUnlockPages clears the
 * flag (and MDL_MAPPED_TO_SYSTEM_VA's mapping stays the caller's). */
static uint64_t mm_probe_and_lock(struct ndis_nt_services *s,const uint32_t *a)
{
    uint32_t mdl[7];
    if(s->runtime->host->irql>2 || a[2]>2 || !rd(s,a[0],mdl,28)) return fault(s,"nt-mdl-probe");
    uint16_t size=(uint16_t)mdl[1],flags=(uint16_t)(mdl[1]>>16);
    const uint32_t va=mdl[4]+mdl[6],bytes=mdl[5];
    const uint32_t pages=(uint32_t)((((uint64_t)(va&4095u))+bytes+4095u)>>12);
    if((flags&0x0002u) || (mdl[4]&4095u) || mdl[6]>4095u || size<28u+pages*4u) return fault(s,"nt-mdl-probe");
    for(uint32_t i=0;i<pages;i++) {
        uint32_t page=(va&~4095u)+i*4096u,first=i?page:va,last=page+4096u<va+bytes?page+4096u:va+bytes,physical=0;
        if(!bytes) break;
        if(!ndis_nt_pool_physical(s->runtime,first,last-first,&physical,NULL)) return fault(s,"nt-mdl-probe-foreign");
        uint32_t pfn=physical>>12;
        if(!wr(s,a[0]+28u+i*4u,&pfn,4)) return fault(s,"nt-mdl-probe");
    }
    flags|=0x0002u;
    return wr(s,a[0]+6,&flags,2)?0:fault(s,"nt-mdl-probe");
}
static uint64_t mm_unlock_pages(struct ndis_nt_services *s,uint32_t at)
{
    uint16_t flags;
    if(s->runtime->host->irql>2 || !rd(s,at+6,&flags,2) || !(flags&0x0002u)) return fault(s,"nt-mdl-unlock");
    flags&=(uint16_t)~0x0002u;
    return wr(s,at+6,&flags,2)?0:fault(s,"nt-mdl-unlock");
}
uint64_t ndis_nt_service(struct ndis_nt_services *s,uint32_t op,uint32_t arguments)
{
    if(!s || !s->runtime || !ndis_host_live(s->runtime->host)) return NDIS_NT_CANCELLED;
    struct ndis_nt_runtime *r=s->runtime;uint32_t a[12]={0};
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
        for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) if(s->key[i].live && s->key[i].value==a[0]) {
            s->key[i].live=false;
            /* Round 32 (agent G): its key object, if one was referenced,
             * stays while references remain (ObpCloseHandle drops the
             * handle's own reference only). */
            for(unsigned o=0;o<NDIS_NT_OBJECTS;o++) if(s->key_object[o].live && !s->key_object[o].closed && s->key_object[o].handle==a[0]) {
                s->key_object[o].closed=true;
                if(!s->key_object[o].references && key_object_release(s,(int)o)<0) return NDIS_NT_INVALID;
            }
            return 0;
        }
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
        int key=key_object_reference(s,a[0],op==45,&count);                 /* round 32 (agent G): key objects */
        if(key<0) return fault(s,"nt-key-object-count");
        if(key) return count;
        int device=device_reference(s,a[0],op==45,&count);                  /* round 23: DEVICE_OBJECTs */
        if(device<0) return fault(s,"nt-device-object-count");
        if(device) return count;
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
    case OP_CONNECT_INTERRUPT:return connect_interrupt(s,a);
    case OP_DISCONNECT_INTERRUPT:return disconnect_interrupt(s,a[0]);
    case OP_GET_DMA_ADAPTER:return get_dma_adapter(s,a);
    case OP_PUT_DMA_ADAPTER:return put_dma_adapter(s,a[0]);
    case OP_ALLOCATE_COMMON_BUFFER:return allocate_common(s,a);
    case OP_FREE_COMMON_BUFFER:return free_common(s,a);
    case OP_ALLOCATE_ADAPTER_CHANNEL:return allocate_channel(s,a,arguments);
    /* IoFlushAdapterBuffers / IoFreeMapRegisters with no map registers (a
     * bus master): TRUE / nothing to free (ReactOS dma.c). */
    case OP_FLUSH_ADAPTER_BUFFERS:
        return dma_index(s,a[0])>=0 && !a[2] && r->host->irql<=2?1:fault(s,"nt-dma-flush");
    case OP_FREE_MAP_REGISTERS:
        return dma_index(s,a[0])>=0 && !a[1]?0:fault(s,"nt-dma-map-registers");
    case OP_FREE_ADAPTER_CHANNEL: {
        int i=dma_index(s,a[0]);
        if(i<0 || !s->dma[i].channel) return fault(s,"nt-dma-channel-not-held");
        s->dma[i].channel=false;return 0;
    }
    case OP_MAP_TRANSFER:return map_transfer(s,a);
    /* HalpDmaGetDmaAlignment: 1. HalReadDmaCounter: a bus master has no
     * system DMA counter to read (0). */
    case OP_GET_DMA_ALIGNMENT:return dma_index(s,a[0])>=0?1:fault(s,"nt-dma-adapter");
    case OP_READ_DMA_COUNTER:return dma_index(s,a[0])>=0?0:fault(s,"nt-dma-adapter");
    case OP_GET_SCATTER_GATHER:return get_scatter_gather(s,a,arguments);
    case OP_PUT_SCATTER_GATHER:return put_scatter_gather(s,a);
    case OP_ZW_CREATE_KEY:return zw_create_key(s,a);
    case OP_ZW_SET_VALUE_KEY:return zw_set_value_key(s,a);
    case OP_QUERY_REGISTRY:return rtl_query_registry(s,a,arguments);
    case OP_CREATE_DEVICE:return io_create_device(s,a);
    case OP_DELETE_DEVICE:return io_delete_device(s,a[0]);
    case OP_ATTACH_DEVICE:return io_attach_device(s,a[0],a[1]);
    case OP_DETACH_DEVICE:return io_detach_device(s,a[0]);
    case OP_ATTACHED_REFERENCE:return io_attached_reference(s,a[0]);
    case OP_REGISTER_INTERFACE:return io_register_interface(s,a);
    case OP_INTERFACE_STATE:return io_interface_state(s,a);
    case OP_INVALIDATE_RELATIONS:return io_invalidate_relations(s,a);
    case OP_PO_CALL_DRIVER:return po_call_driver(s,a,arguments);
    /* PoStartNextPowerIrp: power IRPs are not queued per device in the
     * host, so the next one may always start (ReactOS: nothing to do). */
    case OP_PO_START_NEXT:return built_index(s,a[0])>=0?0:fault(s,"nt-power-irp");
    case OP_PO_SET_STATE:return po_set_state(s,a);
    case OP_PO_REQUEST:return po_request(s,a,arguments);
    case OP_PROBE_AND_LOCK:return mm_probe_and_lock(s,a);
    case OP_UNLOCK_PAGES:return mm_unlock_pages(s,a[0]);
    case OP_SWPRINTF:return crt_printf_as(s,a[0],false,0,a[1],arguments+8,true);
    case OP_IO_CANCEL_LOOP:return io_cancel_irp(s,a,arguments);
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

/* ---- fx-ndis round 25: the PnP manager of a bus-driver host (nt_services.h). */
uint32_t ndis_nt_invalid_request(const struct ndis_nt_services *s)
{ return s && s->veneer_base?s->veneer_base+OP_INVALID_REQUEST*32u:0; }
void ndis_nt_driver_dispatch_init(const struct ndis_nt_services *s,uint8_t object[NDIS_NT_DRIVER_OBJECT])
{
    const uint32_t routine=ndis_nt_invalid_request(s);
    for(unsigned m=0;m<=0x1bu;m++) pe_put32(object+0x38+m*4u,routine);
}
/* A dispatch routine the host may run: the driver's code, or the I/O
 * manager's IopInvalidDeviceRequest (round 26). */
static bool dispatch_routine(struct ndis_nt_services *s,uint32_t routine)
{ return routine==ndis_nt_invalid_request(s) || ntimage_executable(s->runtime->host->image,routine); }
uint32_t ndis_nt_driver_create(struct ndis_nt_services *s,uint32_t start,uint32_t size,uint32_t init,const char *service)
{
    if(!s || !s->runtime || !service || !service[0] || strlen(service)>63) return 0;
    struct ndis_nt_runtime *r=s->runtime;
    const uint32_t units=(uint32_t)strlen(service),buffer_bytes=(units+1u)*2u;
    unsigned free_slot=NDIS_NT_DRIVERS;
    for(unsigned i=0;i<NDIS_NT_DRIVERS;i++) if(!s->driver[i]) { free_slot=i;break; }
    if(free_slot==NDIS_NT_DRIVERS) return 0;
    uint32_t object=ndis_nt_pool(r,0,NDIS_NT_DRIVER_OBJECT+NDIS_NT_DRIVER_EXTENSION,0x76697244u);   /* 'Driv' */
    uint32_t name=object?ndis_nt_pool(r,0,buffer_bytes,0x76697244u):0;
    if(!object || !name) { if(object) (void)ndis_nt_free(r,object);return 0; }
    uint8_t d[NDIS_NT_DRIVER_OBJECT+NDIS_NT_DRIVER_EXTENSION]={0};
    pe_put16(d,4);pe_put16(d+2,NDIS_NT_DRIVER_OBJECT);                    /* IO_TYPE_DRIVER, sizeof(DRIVER_OBJECT) */
    pe_put32(d+0x0c,start);pe_put32(d+0x10,size);pe_put32(d+0x18,object+NDIS_NT_DRIVER_OBJECT);pe_put32(d+0x2c,init);
    ndis_nt_driver_dispatch_init(s,d);                                    /* round 26: IopInvalidDeviceRequest */
    uint8_t *x=d+NDIS_NT_DRIVER_OBJECT;                                   /* DRIVER_EXTENSION */
    pe_put32(x,object);pe_put16(x+0xc,(uint16_t)(units*2u));pe_put16(x+0xe,(uint16_t)buffer_bytes);pe_put32(x+0x10,name);
    uint16_t text[64];
    for(uint32_t i=0;i<=units;i++) text[i]=(uint8_t)service[i];
    if(!wr(s,object,d,sizeof(d)) || !wr(s,name,text,buffer_bytes)) { (void)fault(s,"nt-driver-object");return 0; }
    s->driver[free_slot]=object;return object;
}
/* The kernel's half of IopInvalidDeviceRequest or the PCI PDO's answer: the
 * IRP completed from its current location (no routine of the host's drivers
 * lies below a kernel-built IRP's top location). */
static int pnp_complete_here(struct ndis_nt_services *s,uint32_t irp,uint8_t location,uint32_t status,uint32_t information)
{
    uint32_t iosb[2]={status,information},call[6];
    if(!wr(s,irp+0x18,iosb,8)) return 0;
    int w=irp_walk_begin(s,irp,status,location);
    if(w<0) return 0;
    int step=irp_walk(s,(unsigned)w,call);
    s->completing[w].live=false;
    return !step && s->pnp_call.done;
}
int ndis_nt_pnp_begin(struct ndis_nt_services *s,uint32_t device,uint8_t major,uint8_t minor,const uint32_t parameters[4],
                      uint32_t *routine,uint32_t args[2])
{
    if(!s || !s->runtime || !routine || !args || !parameters) return 0;
    struct ndis_nt_runtime *r=s->runtime;
    *routine=0;args[0]=args[1]=0;
    if(s->pnp_call.live || major>0x1b || r->host->irql) { (void)fault(s,"nt-pnp-call");return 0; }
    uint32_t top=attached_top(s,device),count;
    if(!top || device_reference(s,top,true,&count)!=1) { (void)fault(s,"nt-pnp-device");return 0; }
    s->pnp_call=(__typeof__(s->pnp_call)){.top=top,.live=true};
    /* fx-ndis round 27 (lead decision 4): NDIS's FDO on a bus driver's
     * child forwards every PnP IRP to the PDO below it (ReactOS 0.4.15
     * drivers/network/ndis/ndis/miniport.c NdisIDispatchPnp): START with
     * NdisIForwardIrpAndWait (the next location, a copy of NDIS's), the
     * others with IoSkipCurrentIrpStackLocation (NDIS's own location);
     * QUERY_PNP_DEVICE_STATE first succeeds with the adapter's PnPFlags
     * (none here). NDIS's own START work (MiniportInitialize) follows the
     * completed IRP in the kernel (installed.c). */
    const bool forward=top==r->device_fdo && r->device_child && device_index(s,r->device_child)>=0;
    const uint32_t target=forward?r->device_child:top;
    uint8_t stacks=0;
    if(!rd(s,top+0x30,&stacks,1) || !stacks || stacks>8) { (void)fault(s,"nt-pnp-stack-size");return 0; }
    unsigned b=0;
    uint32_t irp=irp_new(s,stacks,&b);
    if(!ndis_host_live(r->host)) return 0;
    if(!irp) { s->pnp_call.done=true;s->pnp_call.status=0xc000009au;return 1; }   /* STATUS_INSUFFICIENT_RESOURCES */
    s->built[b].pnp=true;s->pnp_call.irp=irp;
    /* IoStatus STATUS_NOT_SUPPORTED/0, the next location copied in, then
     * IoCallDriver: CurrentLocation--, the location's DeviceObject the top. */
    uint8_t head[NDIS_NT_IRP],stack[NDIS_NT_STACK_LOCATION]={0};
    if(!rd(s,irp,head,NDIS_NT_IRP)) { (void)fault(s,"nt-pnp-irp");return 0; }
    pe_put32(head+0x18,0xc00000bbu);pe_put32(head+0x1c,0);
    /* Round 26: IRP_MN_FILTER_RESOURCE_REQUIREMENTS carries the list in
     * IoStatus.Information too (IopSynchronousCall's special case). */
    if(major==0x1b && minor==0x0d) pe_put32(head+0x1c,parameters[0]);
    if(forward && major==0x1b && minor==0x14) pe_put32(head+0x18,0);
    /* Round 28: CANCEL_REMOVE_DEVICE and CANCEL_STOP_DEVICE are forwarded
     * with NdisIForwardIrpAndWait too (NdisIDispatchPnp), the rest skipped. */
    const bool copy=forward && major==0x1b && (minor==0x00 || minor==0x03 || minor==0x06) && stacks>1;
    const uint8_t location=copy?(uint8_t)(stacks-1u):stacks;const uint32_t at=irp+NDIS_NT_IRP+(location-1u)*NDIS_NT_STACK_LOCATION;
    head[0x23]=location;pe_put32(head+0x60,at);
    stack[0]=major;stack[1]=minor;
    for(unsigned i=0;i<4;i++) pe_put32(stack+4+i*4,parameters[i]);
    pe_put32(stack+0x14,top);
    if(copy && !wr(s,at+NDIS_NT_STACK_LOCATION,stack,sizeof(stack))) { (void)fault(s,"nt-pnp-irp");return 0; }   /* NDIS's own */
    pe_put32(stack+0x14,target);
    if(!wr(s,irp,head,NDIS_NT_IRP) || !wr(s,at,stack,sizeof(stack))) { (void)fault(s,"nt-pnp-irp");return 0; }
    uint32_t dispatch=0;
    if(target!=r->device_pdo) {
        uint32_t driver=0;
        if(device_index(s,target)<0 || !rd(s,target+8,&driver,4) || !driver_known(s,driver) || !rd(s,driver+0x38+major*4u,&dispatch,4)) {
            (void)fault(s,"nt-pnp-dispatch");return 0;
        }
        if(dispatch && !dispatch_routine(s,dispatch)) { (void)fault(s,"nt-pnp-dispatch-routine");return 0; }
    }
    if(dispatch) { *routine=dispatch;args[0]=target;args[1]=irp;return 1; }
    uint32_t status=0xc0000010u,information=0;                           /* IopInvalidDeviceRequest */
    if(target==r->device_pdo) {
        status=0xc00000bbu;
        if(!pdo_dispatch(s,stack,&status,&information,-1)) { (void)fault(s,"nt-pnp-pdo");return 0; }
    }
    if(!pnp_complete_here(s,irp,location,status,information)) { (void)fault(s,"nt-pnp-complete");return 0; }
    s->pnp_call.irp=0;return 1;                                               /* answered: the IoStatusBlock is the result */
}
int ndis_nt_pnp_end(struct ndis_nt_services *s,uint32_t returned,uint32_t *status,uint32_t *information)
{
    if(!s || !s->runtime || !s->pnp_call.live || !status || !information) { if(s) (void)fault(s,"nt-pnp-end");return -1; }
    if(!s->pnp_call.done) {
        if(returned==NDIS_NT_PENDING) return 0;
        (void)fault(s,"nt-pnp-irp-not-completed");return -1;
    }
    *status=(returned!=NDIS_NT_PENDING && s->pnp_call.irp)?returned:s->pnp_call.status;
    *information=s->pnp_call.information;
    uint32_t count;s->pnp_call.live=false;
    if(device_reference(s,s->pnp_call.top,false,&count)!=1) { (void)fault(s,"nt-pnp-dereference");return -1; }
    return 1;
}
int ndis_nt_pnp_relations_count(struct ndis_nt_services *s,uint32_t information,unsigned *count)
{
    if(!s || !s->runtime || !count) return 0;
    *count=0;
    if(!information) return 1;
    uint32_t n=0;
    if(!rd(s,information,&n,4) || n>NDIS_NT_DEVICES) { (void)fault(s,"nt-pnp-relations");return 0; }
    *count=n;return 1;
}
int ndis_nt_pnp_relations(struct ndis_nt_services *s,uint32_t information,uint32_t *out,unsigned capacity,unsigned *count)
{
    if(!s || !s->runtime || !count || (capacity && !out)) return 0;
    *count=0;
    if(!information) return 1;
    uint32_t n=0;
    if(!rd(s,information,&n,4) || n>NDIS_NT_DEVICES || n>capacity) { (void)fault(s,"nt-pnp-relations");return 0; }
    for(uint32_t i=0;i<n;i++) {
        uint32_t child=0,flags=0;
        if(!rd(s,information+4+i*4,&child,4) || device_index(s,child)<0) { (void)fault(s,"nt-pnp-relations-object");return 0; }
        for(uint32_t j=0;j<i;j++) if(out[j]==child) { (void)fault(s,"nt-pnp-relations-repeated");return 0; }
        if(!rd(s,child+0x1c,&flags,4)) { (void)fault(s,"nt-pnp-relations-object");return 0; }
        flags|=0x1000u;                                                  /* DO_BUS_ENUMERATED_DEVICE */
        if(!wr(s,child+0x1c,&flags,4)) { (void)fault(s,"nt-pnp-relations-object");return 0; }
        out[i]=child;
    }
    if(!ndis_nt_free(s->runtime,information)) { (void)fault(s,"nt-pnp-relations-free");return 0; }
    *count=n;return 1;
}
int ndis_nt_pnp_id(struct ndis_nt_services *s,uint32_t information,unsigned type,char *out,unsigned capacity)
{
    if(!s || !s->runtime || !out || !capacity || type>3) return 0;
    const bool multi=type==NDIS_NT_PNP_HARDWARE_IDS || type==NDIS_NT_PNP_COMPATIBLE_IDS;
    const unsigned separators=type==NDIS_NT_PNP_INSTANCE_ID?0u:1u;
    if(!information) return 0;
    unsigned at=0,length=0,seen=0,strings=0;bool ok=false;
    for(uint32_t unit=0;unit<4096u;unit++) {
        uint16_t c;
        if(!rd(s,information+unit*2u,&c,2)) { (void)fault(s,"nt-pnp-id-read");return 0; }
        if(!c) {
            if(!multi || !length) {
                ok=multi?strings>0 || !unit:(seen==separators && length);
                if(type==NDIS_NT_PNP_DEVICE_ID && seen!=1) ok=false;
                break;
            }
            if(at>=capacity) break;
            out[at++]=0;length=0;seen=0;strings++;continue;
        }
        if(c<0x20 || c>0x7f || c==',' || length>=199u) break;     /* MAX_DEVICE_ID_LEN 200 with the NUL */
        if(c=='\\' && ++seen>separators) break;
        if(at+1>=capacity) break;
        out[at++]=c==' '?'_':(char)c;length++;
    }
    if(ok && at<capacity) out[at++]=0; else ok=false;
    if(!ndis_nt_free(s->runtime,information)) { (void)fault(s,"nt-pnp-id-free");return 0; }
    return ok;
}
int ndis_nt_pnp_take(struct ndis_nt_services *s,uint32_t information,void *out,uint32_t capacity,uint32_t *bytes)
{
    if(!s || !s->runtime || !out || !bytes) return 0;
    *bytes=0;
    const struct ndis_nt_allocation *a=ndis_nt_allocation_at(s->runtime,information);
    if(!a || a->host) { (void)fault(s,"nt-pnp-buffer");return 0; }
    const uint32_t n=a->bytes;
    const int fits=n<=capacity;
    if(fits && !rd(s,information,out,n)) { (void)fault(s,"nt-pnp-buffer-read");return 0; }
    if(!ndis_nt_free(s->runtime,information)) { (void)fault(s,"nt-pnp-buffer-free");return 0; }
    if(!fits) return 2;
    *bytes=n;return 1;
}
int ndis_nt_pnp_release(struct ndis_nt_services *s,uint32_t device)
{
    uint32_t count;
    if(!s || !s->runtime || device_index(s,device)<0 || device_reference(s,device,false,&count)!=1) { if(s) (void)fault(s,"nt-pnp-release");return 0; }
    return 1;
}
uint32_t ndis_nt_pci_pdo(struct ndis_nt_services *s)
{
    if(!s || !s->runtime) return 0;
    struct ndis_nt_runtime *r=s->runtime;
    if(r->device_pdo) return r->device_pdo;
    uint32_t pdo=ndis_nt_pool(r,0,NDIS_NT_DEVICE_OBJECT,0x7369644e);
    if(!pdo) return 0;
    uint8_t object[NDIS_NT_DEVICE_OBJECT];
    ndis_nt_device_object(object,1,0x04,0x1000,0);
    if(!wr(s,pdo,object,sizeof(object))) { (void)fault(s,"nt-pci-pdo");return 0; }
    r->device_pdo=pdo;return pdo;
}
int ndis_nt_pnp_child_bind(struct ndis_nt_services *s,uint32_t child)
{
    if(!s || !s->runtime) return 0;
    struct ndis_nt_runtime *r=s->runtime;
    if(!child) {
        uint32_t above=0;
        if(r->device_child && r->device_fdo) {
            if(!rd(s,r->device_child+0x10,&above,4)) { (void)fault(s,"nt-pnp-child");return 0; }
            if(above==r->device_fdo && !wr(s,r->device_child+0x10,&(uint32_t){0},4)) { (void)fault(s,"nt-pnp-child");return 0; }
        }
        r->device_child=0;return 1;
    }
    uint32_t flags=0;
    if(r->device_child || device_index(s,child)<0 || !rd(s,child+0x1c,&flags,4) || !(flags&0x1000u)) return 0;
    r->device_child=child;return 1;
}
/* fx-ndis round 27 (lead decision 4): NDIS's AddDevice on the child PDO
 * (ReactOS 0.4.15 NdisIAddDevice: IoCreateDevice FILE_DEVICE_PHYSICAL_
 * NETCARD, then IoAttachDeviceToDeviceStack): the FDO NdisMGetDevice
 * Property returns, StackSize one more than the child's, attached above it. */
int ndis_nt_pnp_child_attach(struct ndis_nt_services *s,uint32_t child)
{
    if(!s || !s->runtime || !ndis_nt_pnp_child_bind(s,child)) return 0;
    struct ndis_nt_runtime *r=s->runtime;
    uint8_t object[NDIS_NT_DEVICE_OBJECT],stack=0;uint32_t above=0;
    if(!rd(s,child+0x30,&stack,1) || !stack || stack>7 || !rd(s,child+0x10,&above,4)) { (void)fault(s,"nt-pnp-child-attach");return 0; }
    if(above && above!=r->device_fdo) return 0;                         /* a filter the bus driver attached: not modelled */
    if(!r->device_fdo) {
        uint32_t fdo=ndis_nt_pool(r,0,NDIS_NT_DEVICE_OBJECT,0x7369644e);
        if(!fdo) return 0;
        ndis_nt_device_object(object,(uint8_t)(stack+1),0x17,0,0);
        if(!wr(s,fdo,object,sizeof(object))) { (void)fault(s,"nt-pnp-child-attach");return 0; }
        r->device_fdo=fdo;
    }
    if(!above && !wr(s,child+0x10,&r->device_fdo,4)) { (void)fault(s,"nt-pnp-child-attach");return 0; }
    return 1;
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
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) s->built[i].live=s->key[i].live=s->key_object[i].live=false; /* pool records, freed with the pool */
    for(unsigned i=0;i<NDIS_NT_COMPLETING;i++) s->completing[i].live=s->dma_call[i].live=false;
    s->pnp_call.live=false;                                              /* round 25: the PnP IRP is pool */
    /* Round 31: control devices, their opens and request are host pool. */
    memset(s->control,0,sizeof(s->control));memset(s->control_open,0,sizeof(s->control_open));
    memset(s->control_call,0,sizeof(s->control_call));
    if(ndis_nt_control_completed) ndis_nt_control_completed(s->context);   /* round 32: their waiters see the host gone */
    /* Round 23: the interrupt object, DMA adapters, scatter/gather lists and
     * query blocks are host pool, released with it; the native owner drains
     * and unbinds the line when the host stops. Created keys hold no value. */
    for(unsigned i=0;i<NDIS_NT_INTERRUPTS;i++) s->interrupt[i].live=false;
    s->dma_operations=0;
    for(unsigned i=0;i<NDIS_NT_DMA_ADAPTERS;i++) s->dma[i].live=false;
    for(unsigned i=0;i<NDIS_NT_OBJECTS;i++) s->sg[i].live=false;
    for(unsigned i=0;i<NDIS_NT_QUERIES;i++) s->query[i].live=false;
    for(unsigned i=0;i<NDIS_NT_CREATED_KEYS;i++) s->created[i].live=false;
    for(unsigned i=0;i<NDIS_NT_DEVICES;i++) s->device[i].live=false;
    for(unsigned i=0;i<NDIS_NT_INTERFACES;i++) s->interface[i].live=false;
    for(unsigned i=0;i<NDIS_NT_COMPLETING;i++) s->dispatching[i].live=s->cancel_call[i].live=false;
    for(unsigned i=0;i<NDIS_NT_DRIVERS;i++) s->driver[i]=0;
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
/* ---- fx-ndis round 31 (lead decision 4): NdisMRegisterDevice --------------
 * The stand-alone control device of an NDIS miniport or intermediate driver
 * (nt_services.h ndis_nt_control_*). ReactOS 0.4.15 drivers/network/ndis/
 * ndis/miniport.c: NdisMRegisterDevice (IoCreateDevice with
 * sizeof(NDIS_M_DEVICE_BLOCK), FILE_DEVICE_NETWORK, not exclusive, then
 * IoCreateSymbolicLink; the block records DeviceObject, SymbolicName and the
 * MajorFunction[] the driver passed), NdisMDeregisterDevice (IoDeleteDevice,
 * IoDeleteSymbolicLink) and NdisGenericIrpHandler (a FILE_DEVICE_NETWORK
 * device's IRP goes to the block's MajorFunction[major]; a NULL entry is
 * completed with STATUS_INVALID_DEVICE_REQUEST). The I/O requests are the
 * ones the NT I/O manager builds for CreateFile, DeviceIoControl and
 * CloseHandle (ReactOS 0.4.15 ntoskrnl/io/iomgr/iofunc.c IopDeviceFsIoControl,
 * file.c IopParseDevice / IopCloseFile; Microsoft "Buffer Descriptions for I/O
 * Control Codes", "IRP_MJ_CREATE", "IRP_MJ_CLEANUP", "IRP_MJ_CLOSE"). */
#define NT_OBJECT_NAME_INVALID 0xc0000033u
#define NT_OBJECT_NAME_COLLISION 0xc0000035u
#define NT_FILE_DEVICE_NETWORK 0x12u
#define NT_FILE_OBJECT 0x70u
static bool control_ci_equal(const char *a,const char *b)
{
    for(;;a++,b++) {
        char x=*a,y=*b;
        if(x>='a' && x<='z') x=(char)(x-32);
        if(y>='a' && y<='z') y=(char)(y-32);
        if(x!=y) return false;
        if(!x) return true;
    }
}
static bool control_ci_prefix(const char *text,const char *prefix)
{
    for(;*prefix;text++,prefix++) {
        char x=*text,y=*prefix;
        if(x>='a' && x<='z') x=(char)(x-32);
        if(y>='a' && y<='z') y=(char)(y-32);
        if(x!=y) return false;
    }
    return true;
}
/* A counted UTF-16 name read from the host: 1 representable (printable
 * ASCII, shorter than NDIS_NT_CONTROL_NAME; out holds it), 2 valid but not
 * representable (out empty), 3 empty, 0 unreadable or malformed. */
static int control_name(struct ndis_nt_services *s,uint32_t string,char out[NDIS_NT_CONTROL_NAME])
{
    uint8_t head[8];
    out[0]=0;
    if(!string || !rd(s,string,head,8)) return 0;
    const uint16_t length=pe_u16(head),maximum=pe_u16(head+2);const uint32_t buffer=pe_u32(head+4);
    if((length&1u) || length>maximum || (length && !buffer)) return 0;
    const unsigned units=length/2u;
    if(!units) return 3;
    bool ascii=units<NDIS_NT_CONTROL_NAME;
    for(unsigned i=0;i<units;i++) {
        uint16_t c;
        if(!rd(s,buffer+i*2u,&c,2)) return 0;
        if(!ascii) continue;
        if(c<0x20 || c>0x7e) { ascii=false;continue; }
        out[i]=(char)c;
    }
    if(!ascii) { out[0]=0;return 2; }
    out[units]=0;return 1;
}
/* The \\.\ name a symbolic link gives user space (the \?? directory), NULL
 * when it gives none. */
static const char *control_leaf(const char *link)
{
    static const char *const prefix[]={"\\DosDevices\\Global\\","\\GLOBAL??\\","\\DosDevices\\","\\??\\"};
    for(unsigned i=0;i<sizeof(prefix)/sizeof(prefix[0]);i++) if(control_ci_prefix(link,prefix[i])) {
        const char *leaf=link+strlen(prefix[i]);
        if(!*leaf) return 0;
        for(const char *c=leaf;*c;c++) if(*c=='\\') return 0;
        return leaf;
    }
    return 0;
}
uint32_t ndis_nt_control_register(struct ndis_nt_services *s,uint32_t driver,uint32_t device_name,uint32_t symbolic_name,
                                  uint32_t majors,uint32_t *device,uint32_t *handle)
{
    if(!s || !s->runtime || !device || !handle) return NDIS_NT_INVALID;
    *device=*handle=0;
    struct ndis_nt_runtime *r=s->runtime;
    if(r->host->irql || !driver || !majors) return (uint32_t)fault(s,"nt-control-register");
    char name[NDIS_NT_CONTROL_NAME],link[NDIS_NT_CONTROL_NAME];
    const int named=control_name(s,device_name,name),linked=control_name(s,symbolic_name,link);
    if(!named || !linked) return (uint32_t)fault(s,"nt-control-name");
    if(named==3 || linked==3) return NT_OBJECT_NAME_INVALID;          /* IoCreateDevice / IoCreateSymbolicLink */
    const char *leaf=linked==1?control_leaf(link):0;
    unsigned slot=NDIS_NT_CONTROLS;
    for(unsigned i=0;i<NDIS_NT_CONTROLS;i++) {
        if(!s->control[i].live) { if(slot==NDIS_NT_CONTROLS) slot=i;continue; }
        if(named==1 && s->control[i].device_name[0] && control_ci_equal(s->control[i].device_name,name)) return NT_OBJECT_NAME_COLLISION;
        /* \DosDevices and \?? are one directory (\GLOBAL?? its global view):
         * reachable links collide by their \\.\ name. */
        const char *own=s->control[i].deleted?0:control_leaf(s->control[i].link);
        if(linked==1 && !s->control[i].deleted && s->control[i].link[0] &&
           ((leaf && own)?control_ci_equal(own,leaf):control_ci_equal(s->control[i].link,link))) return NT_OBJECT_NAME_COLLISION;
    }
    if(leaf && s->link_taken && s->link_taken(s->context,leaf)) return NT_OBJECT_NAME_COLLISION;
    if(slot==NDIS_NT_CONTROLS) return NT_STATUS_INSUFFICIENT_RESOURCES;
    uint32_t major[NDIS_NT_CONTROL_MAJORS];
    if(!rd(s,majors,major,sizeof(major))) return (uint32_t)fault(s,"nt-control-majors");
    /* The wrapper's DRIVER_OBJECT (made by the host) joins its drivers. */
    if(!driver_known(s,driver) && !ndis_nt_driver_object(s,driver)) return NT_STATUS_INSUFFICIENT_RESOURCES;
    const uint32_t create[7]={driver,NDIS_NT_DEVICE_BLOCK,device_name,NT_FILE_DEVICE_NETWORK,0,0,0};
    uint32_t object=0;uint64_t status=device_create(s,create,&object);
    if(status) return (uint32_t)status;
    uint8_t block[NDIS_NT_DEVICE_BLOCK];
    pe_put32(block,object);pe_put32(block+4,symbolic_name);
    for(unsigned m=0;m<NDIS_NT_CONTROL_MAJORS;m++) pe_put32(block+8+m*4u,major[m]);
    uint32_t flags=0;
    if(!wr(s,object+NDIS_NT_DEVICE_OBJECT,block,sizeof(block)) || !rd(s,object+0x1c,&flags,4)) return (uint32_t)fault(s,"nt-control-block");
    flags&=~0x80u;                                                        /* DO_DEVICE_INITIALIZING */
    if(!wr(s,object+0x1c,&flags,4)) return (uint32_t)fault(s,"nt-control-block");
    struct ndis_nt_control *c=&s->control[slot];
    memset(c,0,sizeof(*c));
    c->device=object;c->block=object+NDIS_NT_DEVICE_OBJECT;c->driver=driver;c->symbolic=symbolic_name;
    memcpy(c->major,major,sizeof(major));
    if(named==1) memcpy(c->device_name,name,sizeof(name));
    if(linked==1) memcpy(c->link,link,sizeof(link));
    c->reachable=leaf!=0;c->live=true;
    *device=object;*handle=c->block;return 0;
}
unsigned ndis_nt_control_opens(const struct ndis_nt_services *s,unsigned control)
{
    unsigned n=0;
    if(!s || control>=NDIS_NT_CONTROLS) return 0;
    for(unsigned i=0;i<NDIS_NT_CONTROL_OPENS;i++) n+=s->control_open[i].live && s->control_open[i].control==control;
    return n;
}
uint32_t ndis_nt_control_deregister(struct ndis_nt_services *s,uint32_t handle)
{
    if(!s || !s->runtime) return 0xc0000001u;
    for(unsigned i=0;i<NDIS_NT_CONTROLS;i++) {
        struct ndis_nt_control *c=&s->control[i];
        if(!c->live || c->deleted || c->block!=handle) continue;
        if(s->runtime->host->irql) return (uint32_t)fault(s,"nt-control-deregister");
        /* IoDeleteSymbolicLink: no new open finds it; IoDeleteDevice: the
         * device goes now, or at its last close (ReferenceCount). */
        c->deleted=true;c->reachable=false;
        if(io_delete_device(s,c->device)) return NDIS_NT_INVALID;      /* contained fault */
        if(!ndis_nt_control_opens(s,i)) memset(c,0,sizeof(*c));
        return 0;
    }
    return 0xc0000001u;                                                   /* NDIS_STATUS_FAILURE */
}
int ndis_nt_control_find(const struct ndis_nt_services *s,const char *leaf)
{
    if(!s || !leaf || !*leaf) return -1;
    for(unsigned i=0;i<NDIS_NT_CONTROLS;i++) {
        const struct ndis_nt_control *c=&s->control[i];
        if(!c->live || c->deleted || !c->reachable) continue;
        const char *own=control_leaf(c->link);
        if(own && control_ci_equal(own,leaf)) return (int)i;
    }
    return -1;
}
/* The open's FILE_OBJECT, security context and device reference go
 * (a failed create, or IRP_MJ_CLOSE); a deregistered device's record goes
 * with its last open. */
static int control_release_open(struct ndis_nt_services *s,unsigned o)
{
    struct ndis_nt_runtime *r=s->runtime;
    const unsigned ci=s->control_open[o].control;
    struct ndis_nt_control *c=&s->control[ci];
    uint32_t count;
    ndis_nt_host_free(r,s->control_open[o].file);
    if(s->control_open[o].security) ndis_nt_host_free(r,s->control_open[o].security);
    memset(&s->control_open[o],0,sizeof(s->control_open[o]));
    if(device_reference(s,c->device,false,&count)!=1) return 0;
    if(c->deleted && !ndis_nt_control_opens(s,ci)) memset(c,0,sizeof(*c));
    return 1;
}
static void control_stage_free(struct ndis_nt_services *s,struct ndis_nt_control_call *k)
{
    struct ndis_nt_runtime *r=s->runtime;
    if(k->mdl) (void)ndis_nt_free_mdl(r,k->mdl);
    if(k->system) ndis_nt_host_free(r,k->system);
    if(k->stage) ndis_nt_host_free(r,k->stage);
    k->mdl=k->system=k->stage=0;
}
/* A zeroed host-pool block holding bytes of data (NULL: zeros). */
static uint32_t control_block(struct ndis_nt_services *s,uint32_t bytes,const void *data,uint32_t data_bytes)
{
    struct ndis_nt_runtime *r=s->runtime;
    uint32_t at=ndis_nt_host_pool(r,bytes,0x6c74434eu);                   /* 'NCtl' */
    if(!at) return 0;
    uint8_t zero[256]={0};
    for(uint32_t done=0;done<bytes;) {
        uint32_t n=bytes-done>sizeof(zero)?(uint32_t)sizeof(zero):bytes-done;
        if(!wr(s,at+done,zero,n)) { (void)fault(s,"nt-control-buffer");return 0; }
        done+=n;
    }
    if(data && data_bytes && !wr(s,at,data,data_bytes)) { (void)fault(s,"nt-control-buffer");return 0; }
    return at;
}
static int control_fault(struct ndis_nt_services *s,const char *why) { (void)fault(s,why);return 0; }
/* The kernel's answer without a dispatch routine (NdisGenericIrpHandler on a
 * NULL entry, or no memory for the request): the request is complete. */
static int control_answer(struct ndis_nt_control_call *k,uint32_t status)
{
    k->status=status;k->information=0;k->dispatched=false;
    __atomic_store_n(&k->done,true,__ATOMIC_RELEASE);
    return 1;
}
static struct ndis_nt_control_call *control_call_at(const struct ndis_nt_services *s,unsigned call)
{ return call<NDIS_NT_CONTROL_CALLS && s->control_call[call].live?(struct ndis_nt_control_call *)&s->control_call[call]:0; }
int ndis_nt_control_begin(struct ndis_nt_services *s,const struct ndis_nt_control_request *q,unsigned *open,
                          unsigned *call,uint32_t *routine,uint32_t args[2])
{
    if(!s || !s->runtime || !q || !open || !call || !routine || !args) return 0;
    struct ndis_nt_runtime *r=s->runtime;
    *routine=0;args[0]=args[1]=0;*call=NDIS_NT_CONTROL_CALLS;
    if(!ndis_host_live(r->host)) return 0;
    /* The request is built from the kernel; the host pool serves it at any
     * IRQL up to DISPATCH_LEVEL (an ISR in progress: try again). */
    if(r->host->irql>2) return 3;
    const uint8_t major=q->major;
    if(major!=NDIS_NT_IRP_MJ_CREATE && major!=NDIS_NT_IRP_MJ_CLOSE && major!=NDIS_NT_IRP_MJ_DEVICE_CONTROL &&
       major!=NDIS_NT_IRP_MJ_CLEANUP) return 0;
    if(q->input_bytes>NDIS_NT_CONTROL_BUFFER || q->output_bytes>NDIS_NT_CONTROL_BUFFER ||
       (q->input_bytes && !q->input)) return 0;
    unsigned ci,o;
    if(major==NDIS_NT_IRP_MJ_CREATE) {
        ci=q->control;
        if(ci>=NDIS_NT_CONTROLS || !s->control[ci].live || s->control[ci].deleted) return 0;
        o=0;while(o<NDIS_NT_CONTROL_OPENS && s->control_open[o].live) o++;
    } else {
        o=q->open;
        if(o>=NDIS_NT_CONTROL_OPENS || !s->control_open[o].live) return 0;
        ci=s->control_open[o].control;
        /* IRP_MJ_CLOSE goes when the file object's last reference does
         * (ReactOS 0.4.15 io/iomgr/file.c IopDeleteFile): every IRP on it
         * holds one, so none may be in progress (a completed request whose
         * results wait for their reader holds none). */
        if(major==NDIS_NT_IRP_MJ_CLOSE)
            for(unsigned i=0;i<NDIS_NT_CONTROL_CALLS;i++)
                if(s->control_call[i].live && s->control_call[i].open==o && !s->control_call[i].done) return 0;
    }
    unsigned slot=0;while(slot<NDIS_NT_CONTROL_CALLS && s->control_call[slot].live) slot++;
    if(slot==NDIS_NT_CONTROL_CALLS) return 2;
    struct ndis_nt_control *c=&s->control[ci];
    struct ndis_nt_control_call *k=&s->control_call[slot];
    memset(k,0,sizeof(*k));
    k->live=true;k->control=(uint8_t)ci;k->major=major;
    k->input_bytes=q->input_bytes;k->output_bytes=q->output_bytes;
    k->method=major==NDIS_NT_IRP_MJ_DEVICE_CONTROL?(uint8_t)(q->code&3u):0;
    *call=slot;
    if(major==NDIS_NT_IRP_MJ_CREATE) {
        if(o==NDIS_NT_CONTROL_OPENS) { k->open=NDIS_NT_CONTROL_OPENS;return control_answer(k,NT_STATUS_INSUFFICIENT_RESOURCES); }
        /* IopParseDevice: the FILE_OBJECT (Type 5, Size 0x70, its device, the
         * access granted and the sharing asked, FO_SYNCHRONOUS_IO unless the
         * caller asked for overlapped I/O, the Lock synchronization and
         * Event notification events, both not signalled), the
         * IO_SECURITY_CONTEXT {SecurityQos, AccessState, DesiredAccess,
         * FullCreateOptions} and a reference on the device. */
        uint32_t count;
        uint32_t file=control_block(s,NT_FILE_OBJECT,0,0),security=file?control_block(s,16,0,0):0;
        if(!ndis_host_live(r->host)) { memset(k,0,sizeof(*k));return 0; }
        if(!file || !security) {
            if(file) ndis_nt_host_free(r,file);
            k->open=NDIS_NT_CONTROL_OPENS;return control_answer(k,NT_STATUS_INSUFFICIENT_RESOURCES);
        }
        const uint32_t a=q->access;
        const bool all=(a&0x10000000u)!=0,read=all || (a&0x80000001u),write=all || (a&0x40000006u),erase=all || (a&0x00010000u);
        uint8_t f[NT_FILE_OBJECT]={0};
        pe_put16(f,5);pe_put16(f+2,NT_FILE_OBJECT);pe_put32(f+4,c->device);
        f[0x26]=read;f[0x27]=write;f[0x28]=erase;f[0x29]=(q->share&1u)!=0;f[0x2a]=(q->share&2u)!=0;f[0x2b]=(q->share&4u)!=0;
        pe_put32(f+0x2c,q->overlapped?0u:0x2u);                          /* FO_SYNCHRONOUS_IO */
        f[0x4c]=1;f[0x4e]=4;pe_put32(f+0x54,file+0x54);pe_put32(f+0x58,file+0x54);
        f[0x5c]=0;f[0x5e]=4;pe_put32(f+0x64,file+0x64);pe_put32(f+0x68,file+0x64);
        uint32_t context[4]={0,0,a,0};
        if(!wr(s,file,f,sizeof(f)) || !wr(s,security,context,sizeof(context))) { memset(k,0,sizeof(*k));return control_fault(s,"nt-control-file"); }
        if(device_reference(s,c->device,true,&count)!=1) { memset(k,0,sizeof(*k));return control_fault(s,"nt-control-reference"); }
        s->control_open[o]=(__typeof__(s->control_open[0])){.file=file,.security=security,.control=(uint8_t)ci,.live=true};
    }
    k->open=o;*open=o;
    const uint32_t file=s->control_open[o].file;
    uint8_t stacks=0;
    if(!rd(s,c->device+0x30,&stacks,1) || !stacks || stacks>8) return control_fault(s,"nt-control-stack-size");
    const uint32_t dispatch=c->major[major];
    if(!dispatch) return control_answer(k,NT_STATUS_INVALID_DEVICE_REQUEST);   /* NdisGenericIrpHandler */
    if(!dispatch_routine(s,dispatch)) return control_fault(s,"nt-control-dispatch-routine");
    /* The buffers by TransferType, staged in host pool. */
    uint32_t flags=0,system=0,stage=0,mdl=0,user=0,type3=0;
    const uint32_t in=q->input_bytes,out=q->output_bytes;
    if(major==NDIS_NT_IRP_MJ_DEVICE_CONTROL) {
        const uint8_t method=k->method;
        if(method==0) {                                                   /* METHOD_BUFFERED */
            const uint32_t n=in>out?in:out;
            if(n) {
                system=control_block(s,n,q->input,in);
                if(!system) return ndis_host_live(r->host)?control_answer(k,NT_STATUS_INSUFFICIENT_RESOURCES):0;
                flags=0x30u|(out?0x40u:0);                               /* IRP_BUFFERED_IO|IRP_DEALLOCATE_BUFFER|IRP_INPUT_OPERATION */
            }
        } else {
            if(in) {
                system=control_block(s,in,q->input,in);
                if(!system) return ndis_host_live(r->host)?control_answer(k,NT_STATUS_INSUFFICIENT_RESOURCES):0;
                if(method!=3) flags=0x30u;
            }
            if(out) {
                stage=control_block(s,out,q->output,q->output?out:0);
                if(stage && method!=3) mdl=ndis_nt_mdl(r,stage,out);
                if(!stage || (method!=3 && !mdl)) {
                    k->system=system;k->stage=stage;control_stage_free(s,k);
                    return ndis_host_live(r->host)?control_answer(k,NT_STATUS_INSUFFICIENT_RESOURCES):0;
                }
            }
            if(method==3) { type3=system;user=stage;system=0;k->system=type3; }
        }
    }
    if(!k->system) k->system=system;
    k->stage=stage;k->mdl=mdl;
    unsigned b=0;
    const uint32_t irp=irp_new(s,stacks,&b);
    if(!ndis_host_live(r->host)) return 0;
    if(!irp) { control_stage_free(s,k);return control_answer(k,NT_STATUS_INSUFFICIENT_RESOURCES); }
    s->built[b].control=true;k->irp=irp;
    uint8_t head[NDIS_NT_IRP],stack[NDIS_NT_STACK_LOCATION]={0};
    if(!rd(s,irp,head,NDIS_NT_IRP)) return control_fault(s,"nt-control-irp");
    if(major==NDIS_NT_IRP_MJ_CREATE) flags|=0x84u;                       /* IRP_CREATE_OPERATION|IRP_SYNCHRONOUS_API */
    if(major==NDIS_NT_IRP_MJ_CLOSE) flags|=0x404u;                       /* IRP_CLOSE_OPERATION|IRP_SYNCHRONOUS_API */
    if(major==NDIS_NT_IRP_MJ_CLEANUP) flags|=0x404u;                     /* IopCloseFile: the same flags */
    pe_put32(head+4,mdl);pe_put32(head+8,flags);pe_put32(head+0xc,system);head[0x20]=1;   /* RequestorMode UserMode */
    pe_put32(head+0x3c,user);pe_put32(head+0x64,file);                   /* UserBuffer, Tail.Overlay.OriginalFileObject */
    const uint8_t location=stacks;const uint32_t at=irp+NDIS_NT_IRP+(location-1u)*NDIS_NT_STACK_LOCATION;
    head[0x23]=location;pe_put32(head+0x60,at);
    stack[0]=major;
    if(major==NDIS_NT_IRP_MJ_CREATE) {
        pe_put32(stack+4,s->control_open[o].security);
        /* FILE_OPEN, FILE_NON_DIRECTORY_FILE and, for a synchronous open,
         * FILE_SYNCHRONOUS_IO_NONALERT (kernelbase CreateFile). */
        pe_put32(stack+8,(1u<<24)|(q->overlapped?0x40u:0x60u));
        pe_put16(stack+0xc,0x80u);pe_put16(stack+0xe,(uint16_t)(q->share&7u));
    } else if(major==NDIS_NT_IRP_MJ_DEVICE_CONTROL) {
        pe_put32(stack+4,out);pe_put32(stack+8,in);pe_put32(stack+0xc,q->code);pe_put32(stack+0x10,type3);
    }
    pe_put32(stack+0x14,c->device);pe_put32(stack+0x18,file);
    if(!wr(s,irp,head,NDIS_NT_IRP) || !wr(s,at,stack,sizeof(stack))) return control_fault(s,"nt-control-irp");
    k->dispatched=true;
    *routine=dispatch;args[0]=c->device;args[1]=irp;return 1;
}
int ndis_nt_control_done(const struct ndis_nt_services *s,unsigned call)
{
    const struct ndis_nt_control_call *k=s?control_call_at(s,call):0;
    if(!k) return -1;
    return !k->cancel && __atomic_load_n(&k->done,__ATOMIC_ACQUIRE)?1:0;
}
int ndis_nt_control_end(struct ndis_nt_services *s,unsigned call,uint32_t returned,uint32_t *status,uint32_t *information,
                        void *output,uint32_t output_capacity,uint32_t *output_bytes)
{
    if(!s || !s->runtime || !status || !information || !output_bytes) return -1;
    *status=*information=*output_bytes=0;
    struct ndis_nt_control_call *k=control_call_at(s,call);
    if(!k) return -1;
    if(k->cancel) return 0;                  /* the I/O manager's cancel routine call has not returned */
    if(!__atomic_load_n(&k->done,__ATOMIC_ACQUIRE)) {
        if(returned==NDIS_NT_PENDING) return 0;
        (void)fault(s,"nt-control-irp-not-completed");return -1;
    }
    /* The caller sees the dispatch routine's status unless it pended (then
     * the IoStatusBlock's, as NtDeviceIoControlFile waits for it). */
    const uint32_t iosb=k->status;
    *status=(k->dispatched && returned!=NDIS_NT_PENDING)?returned:iosb;
    *information=k->information;
    uint32_t copy=0,from=0;
    if(k->major==NDIS_NT_IRP_MJ_DEVICE_CONTROL && k->dispatched) {
        const uint8_t method=k->method;const uint32_t out=k->output_bytes;
        if(method==0 && !nt_error(iosb)) { copy=*information<out?*information:out;from=k->system; }
        else if(method==2 || method==3) { copy=out;from=k->stage; }
        if(copy>output_capacity) copy=output_capacity;
        if(copy && (!output || !from || !rd(s,from,output,copy))) { (void)fault(s,"nt-control-output");return -1; }
    }
    *output_bytes=copy;
    control_stage_free(s,k);
    const uint8_t major=k->major;const unsigned o=k->open;
    const bool failed_create=major==NDIS_NT_IRP_MJ_CREATE && (int32_t)*status<0;
    memset(k,0,sizeof(*k));
    if(o<NDIS_NT_CONTROL_OPENS && s->control_open[o].live && (failed_create || major==NDIS_NT_IRP_MJ_CLOSE) &&
       !control_release_open(s,o)) { (void)fault(s,"nt-control-release");return -1; }
    return 1;
}
/* ---- fx-ndis round 32 (lead decision 2): the I/O manager's IoCancelIrp of
 * a control request (NtCancelIoFile for CancelIo/CancelIoEx, IoCancelThreadIo
 * when the issuing thread or process ends). ReactOS 0.4.15 ntoskrnl/io/iomgr/
 * irp.c IoCancelIrp: under the cancel spin lock Irp->Cancel = TRUE and
 * CancelRoutine exchanged with NULL; a routine of an IRP already completed
 * is CANCEL_STATE_IN_COMPLETED_IRP; otherwise CancelIrql records the IRQL the
 * lock was acquired from (APC_LEVEL: file.c NtCancelIoFile and irp.c
 * IoCancelThreadIo raise to it first) and CancelRoutine(DeviceObject of the
 * current location, Irp) runs holding the lock, which it releases with
 * IoReleaseCancelSpinLock(Irp->CancelIrql). Without a routine the lock is
 * released and the IRP stays with its driver, Cancel set (the driver's
 * queueing logic sees it). */
int ndis_nt_control_cancel(struct ndis_nt_services *s,unsigned call,uint32_t *routine,uint32_t args[2])
{
    if(!s || !s->runtime || !routine || !args) return -1;
    *routine=0;args[0]=args[1]=0;
    struct ndis_nt_control_call *k=control_call_at(s,call);
    if(!k || k->cancel || !ndis_host_live(s->runtime->host)) return -1;
    if(__atomic_load_n(&k->done,__ATOMIC_ACQUIRE) || !k->dispatched || !k->irp) return 0;
    if(s->cancel_lock) return 2;
    const uint32_t irp=k->irp;
    uint32_t handler=0,zero=0;uint8_t cancel=1,apc=1,head[NDIS_NT_IRP];
    if(built_index(s,irp)<0) { (void)fault(s,"nt-control-cancel-irp");return -1; }
    if(!wr(s,irp+0x24,&cancel,1) || !rd(s,irp+0x38,&handler,4) || !wr(s,irp+0x38,&zero,4) || !rd(s,irp,head,NDIS_NT_IRP))
        { (void)fault(s,"nt-control-cancel");return -1; }
    if(!handler) return 0;
    if(head[0x23]>head[0x22]+1u || head[0x23]<1) { (void)fault(s,"nt-irp-cancel-completed");return -1; }
    uint32_t device=0;
    if(!wr(s,irp+0x25,&apc,1) || !rd(s,pe_u32(head+0x60)+0x14,&device,4)) { (void)fault(s,"nt-control-cancel");return -1; }
    if(!ntimage_executable(s->runtime->host->image,handler)) { (void)fault(s,"nt-control-cancel-routine");return -1; }
    k->cancel=true;k->cancel_token=0;
    *routine=handler;args[0]=device;args[1]=irp;return 1;
}
int ndis_nt_control_cancel_queued(struct ndis_nt_services *s,unsigned call,uint32_t token)
{
    struct ndis_nt_control_call *k=s && s->runtime?control_call_at(s,call):0;
    if(!k || !k->cancel || k->cancel_token || !token) return 0;
    if(!ndis_nt_call_raised(s->runtime,token,1,2,&s->cancel_lock)) return 0;
    k->cancel_token=token;return 1;
}
int ndis_nt_control_cancel_end(struct ndis_nt_services *s,unsigned call)
{
    struct ndis_nt_control_call *k=s && s->runtime?control_call_at(s,call):0;
    if(!k || !k->cancel) return -1;
    bool started=false,conflict=false;
    ndis_nt_call_raised_end(s->runtime,k->cancel_token,&started,&conflict);
    k->cancel=false;k->cancel_token=0;
    /* "A Cancel routine cannot be holding the system cancel spin lock when
     * it returns control" (Microsoft, Implementing a Cancel Routine). */
    if(!started || conflict) { (void)fault(s,"nt-control-cancel-start");return -1; }
    if(s->cancel_lock) { (void)fault(s,"nt-cancel-lock-kept");return -1; }
    return 1;
}
