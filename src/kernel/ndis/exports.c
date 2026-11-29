/* SPDX-License-Identifier: GPL-2.0-only
 * Native shim ABI reservations for ND6/ND7 and f6-06. No success stubs or guessed
 * NT5 ordinals. Kernel addresses remain zero; implemented entries require pinned user veneers.
 * Stack bytes describe stack arguments (fastcall register arguments excluded).
 * Sources and ordinal admission rule: docs/design/ndis-loader-boundary.md. */
#include "ntimage.h"
#define S(m,n,b) {m,n,NDIS_NO_ORDINAL,b,NDIS_ABI_STDCALL,NDIS_FUNCTION,0,false}
#define F(m,n,b) {m,n,NDIS_NO_ORDINAL,b,NDIS_ABI_FASTCALL,NDIS_FUNCTION,0,false}
#define U(m,n,b,a) {m,n,NDIS_NO_ORDINAL,b,a,NDIS_FUNCTION,0,true}
#define C(m,n) {m,n,NDIS_NO_ORDINAL,0,NDIS_ABI_CDECL,NDIS_FUNCTION,0,false}
static const struct ndis_export exports[] = {
#define ND(name,args,bytes,implemented) {"NDIS.SYS",#name,NDIS_NO_ORDINAL,bytes,bytes?NDIS_ABI_STDCALL:NDIS_ABI_CDECL,NDIS_FUNCTION,0,implemented},
#include "ndis_exports.def"
#undef ND
    S("NTOSKRNL.EXE","MmGetSystemRoutineAddress",4),
    U("NTOSKRNL.EXE","KeInitializeDpc",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeInsertQueueDpc",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeRemoveQueueDpc",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeSetTimer",16,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeCancelTimer",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeInitializeEvent",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeSetEvent",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeResetEvent",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeWaitForSingleObject",20,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeWaitForMultipleObjects",32,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeInitializeSemaphore",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeReleaseSemaphore",16,NDIS_ABI_STDCALL),

    {"NTOSKRNL.EXE","KeTickCount",NDIS_NO_ORDINAL,0,NDIS_ABI_DATA,NDIS_DATA,0,true},
    U("HAL.DLL","KfRaiseIrql",0,NDIS_ABI_FASTCALL), U("HAL.DLL","KfLowerIrql",0,NDIS_ABI_FASTCALL),

    U("NTOSKRNL.EXE","InterlockedPopEntrySList",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","InterlockedPushEntrySList",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","IoFreeMdl",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IofCompleteRequest",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","KeBugCheckEx",20,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeInitializeSpinLock",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeQueryTimeIncrement",0,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KefAcquireSpinLockAtDpcLevel",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","KefReleaseSpinLockFromDpcLevel",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","MmMapLockedPagesSpecifyCache",24,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","RtlAppendUnicodeStringToString",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","RtlCopyUnicodeString",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","RtlInitUnicodeString",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","RtlEqualUnicodeString",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","WRITE_REGISTER_UCHAR",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","WRITE_REGISTER_ULONG",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","WRITE_REGISTER_USHORT",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ZwClose",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ZwOpenFile",24,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","_alldiv",16,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","_allmul",16,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","strncpy",0,NDIS_ABI_CDECL),
    U("HAL.DLL","KeGetCurrentIrql",0,NDIS_ABI_STDCALL),
    U("HAL.DLL","KeStallExecutionProcessor",4,NDIS_ABI_STDCALL),
    U("HAL.DLL","KfAcquireSpinLock",0,NDIS_ABI_FASTCALL),
    U("HAL.DLL","KfReleaseSpinLock",0,NDIS_ABI_FASTCALL),
    U("HAL.DLL","READ_PORT_UCHAR",4,NDIS_ABI_STDCALL),
    U("HAL.DLL","READ_PORT_ULONG",4,NDIS_ABI_STDCALL),
    U("HAL.DLL","READ_PORT_USHORT",4,NDIS_ABI_STDCALL),
    U("HAL.DLL","WRITE_PORT_UCHAR",8,NDIS_ABI_STDCALL),
    U("HAL.DLL","WRITE_PORT_ULONG",8,NDIS_ABI_STDCALL),
    U("HAL.DLL","WRITE_PORT_USHORT",8,NDIS_ABI_STDCALL),
    /* fx-ndis round 10 (nt_services.c operations 41-52). */
    U("NTOSKRNL.EXE","ExCreateCallback",16,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ExRegisterCallback",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ExUnregisterCallback",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ExNotifyCallback",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ObfReferenceObject",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","ObfDereferenceObject",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","strncmp",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","wcslen",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","ZwOpenSection",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ZwMapViewOfSection",40,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ZwUnmapViewOfSection",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ZwPowerInformation",20,NDIS_ABI_STDCALL),
    /* fx-ndis round 19 (nt_services.c operations 53-99): the pack miniports'
     * imports, Realtek Rtnic.sys's first. Native veneers carry no trap. */
    U("NTOSKRNL.EXE","_allrem",16,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","_aulldiv",16,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","_aullrem",16,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","_allshl",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","_allshr",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","_aullshr",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","ExAllocatePoolWithTag",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ExFreePool",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ExInitializeNPagedLookasideList",28,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ExDeleteNPagedLookasideList",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ExInterlockedPopEntrySList",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","ExInterlockedPushEntrySList",4,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","KeQuerySystemTime",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeQueryTickCount",4,NDIS_ABI_STDCALL),
    U("HAL.DLL","KeRaiseIrqlToDpcLevel",0,NDIS_ABI_STDCALL),
    U("HAL.DLL","KeLowerIrql",4,NDIS_ABI_STDCALL),
    U("HAL.DLL","KeQueryPerformanceCounter",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","memcpy",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","memset",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","strlen",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","strrchr",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","strstr",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","wcscpy",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","wcsstr",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","atoi",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","strncat",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","_wcsupr",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","sprintf",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","_snprintf",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","_vsnprintf",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","DbgPrint",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","InterlockedExchange",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","ExInterlockedAddLargeStatistic",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","RtlInitAnsiString",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","RtlAnsiStringToUnicodeString",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","RtlUnicodeStringToAnsiString",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","RtlFreeUnicodeString",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","RtlUnicodeStringToInteger",12,NDIS_ABI_STDCALL),
    U("HAL.DLL","READ_PORT_BUFFER_UCHAR",12,NDIS_ABI_STDCALL),
    U("HAL.DLL","READ_PORT_BUFFER_USHORT",12,NDIS_ABI_STDCALL),
    U("HAL.DLL","READ_PORT_BUFFER_ULONG",12,NDIS_ABI_STDCALL),
    U("HAL.DLL","WRITE_PORT_BUFFER_UCHAR",12,NDIS_ABI_STDCALL),
    U("HAL.DLL","WRITE_PORT_BUFFER_USHORT",12,NDIS_ABI_STDCALL),
    U("HAL.DLL","WRITE_PORT_BUFFER_ULONG",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","MmMapIoSpace",16,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","MmUnmapIoSpace",8,NDIS_ABI_STDCALL),
    /* fx-ndis round 20 (nt_services.c operations 100-101): the WDM IRP path
     * (ReactOS 0.4.15 ntoskrnl/io/iomgr/irp.c). */
    U("NTOSKRNL.EXE","IoBuildSynchronousFsdRequest",28,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IofCallDriver",0,NDIS_ABI_FASTCALL),
    /* fx-ndis round 20 (operations 102-103): the service key view
     * (ReactOS 0.4.15 ntoskrnl/config/ntapi.c, cmvalche.c). */
    U("NTOSKRNL.EXE","ZwOpenKey",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ZwQueryValueKey",24,NDIS_ABI_STDCALL),
    /* fx-ndis round 20 (operations 104-106): contiguous memory. */
    U("NTOSKRNL.EXE","MmAllocateContiguousMemorySpecifyCache",32,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","MmFreeContiguousMemorySpecifyCache",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","MmGetPhysicalAddress",4,NDIS_ABI_STDCALL),
    /* fx-ndis round 20 (operations 107-110): WMI registration and tracing,
     * the cancel spin lock. */
    U("NTOSKRNL.EXE","IoWMIRegistrationControl",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","WmiQueryTraceInformation",20,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","WmiTraceMessage",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","IoReleaseCancelSpinLock",4,NDIS_ABI_STDCALL),
    /* fx-ndis round 21 (nt_services.c operations 111-122 and the
     * IoFileObjectType data export in the tick page). */
    U("NTOSKRNL.EXE","KeClearEvent",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoAllocateIrp",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoFreeIrp",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoCancelIrp",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoBuildDeviceIoControlRequest",36,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoGetRelatedDeviceObject",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ObReferenceObjectByHandle",24,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoRegisterPlugPlayNotification",28,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoUnregisterPlugPlayNotification",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoGetDeviceProperty",20,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoAllocateErrorLogEntry",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoWriteErrorLogEntry",4,NDIS_ABI_STDCALL),
    /* fx-ndis round 22: NVIDIA's NVNRM.SYS/NVSNPU.SYS/nvnetbus.sys (DPCs,
     * timers, the cancel lock, remove locks) and the CRT/RTL helpers. */
    U("NTOSKRNL.EXE","KeInitializeTimer",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeInitializeTimerEx",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","KeSetTimerEx",20,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoAcquireCancelSpinLock",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoInitializeRemoveLockEx",20,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoAcquireRemoveLockEx",20,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoReleaseRemoveLockEx",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoReleaseRemoveLockAndWaitEx",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","isdigit",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","memmove",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","RtlCompareMemory",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","InterlockedIncrement",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","InterlockedDecrement",0,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","InterlockedCompareExchange",4,NDIS_ABI_FASTCALL),
    U("NTOSKRNL.EXE","KeQueryInterruptTime",0,NDIS_ABI_STDCALL),
    {"NTOSKRNL.EXE","IoFileObjectType",NDIS_NO_ORDINAL,0,NDIS_ABI_DATA,NDIS_DATA,0,true},
    /* fx-ndis round 23 (nt_services.c operations 151-174): NVNRM.SYS's
     * interrupt object, DMA adapter and service-key writes. The Ciuki*
     * entries are DMA_OPERATIONS members HAL.DLL does not export by name
     * (ReactOS 0.4.15 hal/halx86/generic/dma.c HalPutDmaAdapter,
     * HalpDmaGetDmaAlignment, HalGetScatterGatherList, HalPutScatterGatherList
     * and the AllocateAdapterChannel member), as CiukiEthReceive is for NDIS. */
    U("NTOSKRNL.EXE","IoConnectInterrupt",44,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoDisconnectInterrupt",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoGetDmaAdapter",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","CiukiPutDmaAdapter",4,NDIS_ABI_STDCALL),
    U("HAL.DLL","HalAllocateCommonBuffer",16,NDIS_ABI_STDCALL),
    U("HAL.DLL","HalFreeCommonBuffer",24,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","CiukiAllocateAdapterChannel",20,NDIS_ABI_STDCALL),
    U("HAL.DLL","IoFlushAdapterBuffers",24,NDIS_ABI_STDCALL),
    U("HAL.DLL","IoFreeAdapterChannel",4,NDIS_ABI_STDCALL),
    U("HAL.DLL","IoFreeMapRegisters",12,NDIS_ABI_STDCALL),
    U("HAL.DLL","IoMapTransfer",24,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","CiukiGetDmaAlignment",4,NDIS_ABI_STDCALL),
    U("HAL.DLL","HalReadDmaCounter",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","CiukiGetScatterGatherList",32,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","CiukiPutScatterGatherList",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ZwCreateKey",28,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","ZwSetValueKey",24,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","RtlQueryRegistryValues",20,NDIS_ABI_STDCALL),
    /* fx-ndis round 23 (operations 175-194): nvnetbus.sys (ReactOS 0.4.15
     * ntoskrnl/io/iomgr/device.c, io/iomgr/deviface.c, io/pnpmgr/pnpmgr.c,
     * po/power.c, mm/ARM3/mdlsup.c; sdk/lib/crt for swprintf and the MSVC
     * SEH frame handler). */
    U("NTOSKRNL.EXE","IoCreateDevice",28,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoDeleteDevice",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoAttachDeviceToDeviceStack",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoDetachDevice",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoGetAttachedDeviceReference",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoRegisterDeviceInterface",16,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoSetDeviceInterfaceState",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","IoInvalidateDeviceRelations",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","PoCallDriver",8,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","PoStartNextPowerIrp",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","PoSetPowerState",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","PoRequestPowerIrp",24,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","MmProbeAndLockPages",12,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","MmUnlockPages",4,NDIS_ABI_STDCALL),
    U("NTOSKRNL.EXE","swprintf",0,NDIS_ABI_CDECL),
    U("NTOSKRNL.EXE","_except_handler3",0,NDIS_ABI_CDECL),
    /* fx-ndis round 26 (operation 198): the I/O manager's
     * IopInvalidDeviceRequest (ReactOS 0.4.15 ntoskrnl/io/iomgr/driver.c),
     * which no Windows module exports; MajorFunction entries point at it. */
    U("NTOSKRNL.EXE","CiukiInvalidDeviceRequest",8,NDIS_ABI_STDCALL),
};
#undef S
#undef F
#undef C
#undef U
static bool equal(const char *a,const char *b,bool fold) {
    if(!a || !b) return false;
    for(;;a++,b++) {
        unsigned x=(unsigned char)*a,y=(unsigned char)*b;
        if(fold) { if(x>='a'&&x<='z') x-=32; if(y>='a'&&y<='z') y-=32; }
        if(x!=y) return false;
        if(!x) return true;
    }
}
const struct ndis_export *ndis_exports(size_t *n) { *n=sizeof(exports)/sizeof(exports[0]); return exports; }
const struct ndis_export *ndis_export_find(const struct ndis_export *table,size_t n,
                                         const char *module,const char *name,uint16_t ordinal) {
    if(!table) return 0;
    for(size_t i=0;i<n;i++) if(equal(module,table[i].module,true) &&
        (name?equal(name,table[i].name,false):(ordinal && ordinal==table[i].ordinal))) return &table[i];
    return 0;
}
uint32_t ndis_export_address(const struct ndis_export *e,const char **reason) {
    *reason=!e?"unknown-export":!e->implemented||!e->address?"unimplemented-export":0;
    return *reason?0:e->address;
}
uint32_t ndis_routine_address(const struct ndis_export *table,size_t n,const uint16_t *name,
                             uint16_t bytes,bool ndis_module) {
    char ascii[256];
    if(!name || !bytes || (bytes&1) || bytes/2>=sizeof(ascii)) return 0;
    for(unsigned i=0;i<bytes/2;i++) { if(!name[i] || name[i]>127) return 0; ascii[i]=(char)name[i]; }
    ascii[bytes/2]=0;
    const char *reason;
    const struct ndis_export *e=ndis_export_find(table,n,ndis_module?"NDIS.SYS":"NTOSKRNL.EXE",ascii,0);
    if(!e && !ndis_module) e=ndis_export_find(table,n,"HAL.DLL",ascii,0);
    if(!e || e->kind!=NDIS_FUNCTION) return 0;
    return ndis_export_address(e,&reason);
}
uint32_t ndis_mm_get_system_routine_address(const uint16_t *name,uint16_t bytes) {
    size_t n; const struct ndis_export *table=ndis_exports(&n);
    return ndis_routine_address(table,n,name,bytes,false);
}
uint32_t ndis_get_routine_address(const uint16_t *name,uint16_t bytes) {
    size_t n; const struct ndis_export *table=ndis_exports(&n);
    return ndis_routine_address(table,n,name,bytes,true);
}
