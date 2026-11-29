/* Process-local NT/HAL veneer and validated scalar service. GPL-2.0-only */
#ifndef CIUKI_NDIS_NT_SERVICES_H
#define CIUKI_NDIS_NT_SERVICES_H
#include "nt_runtime.h"
#include <ciuki/abi.h>
struct ndis_user_export;
struct ndp_manifest;
struct ndp_value_view;
/* 198 slots (176 functions; the second slots of memcpy, memmove and
 * RtlCompareMemory; slots 3, 101 and 114, which IofCompleteRequest,
 * IofCallDriver and IoCancelIrp left for their loops; eight callback loops
 * of three slots each), KeTickCount and IoFileObjectType (round 23). */
#define NDIS_NT_EXPORTS 200u
/* DbgPrint: one bounded log line per call, at most this many per host. */
#define NDIS_NT_DEBUG_TEXT 160u
#define NDIS_NT_DEBUG_LINES 64u
struct ndis_nt_file { uint16_t name[256]; uint16_t bytes; bool present; };
struct ndis_nt_irp {
    uint32_t address,status_address,generation,maximum_information;
    void *context;
    void (*complete)(void *,int32_t,uint32_t);
    bool live;
};
/* Cached power facts for ZwPowerInformation (kernel power provider). */
#define NDIS_NT_POWER_BATTERIES 4u
struct ndis_nt_power_facts {
    bool acpi,apm,standby,hibernate,soft_off,lid;
    uint32_t ac; /* 0 offline, 1 online, 2 backup, other unknown */
    unsigned batteries;
    struct { uint32_t present,unit,state,full,remaining,rate,voltage,seconds; } battery[NDIS_NT_POWER_BATTERIES];
    /* The console desktop's power settings (call 73 POLICY version 2);
     * without them, the CiukiOS defaults (ndis_nt_power_defaults). */
    bool settings_valid;
    struct ciuki_power_policy2 settings;
};
/* The CiukiOS defaults as the desktop applies them before a user chose
 * (apps/desktop/power_policy.c pp_defaults and pp_active): Portable/Laptop
 * with battery bays, Always On on APM without one, Home/Office Desk. */
void ndis_nt_power_defaults(const struct ndis_nt_power_facts *,struct ciuki_power_policy2 *);
/* Windows records: SYSTEM_POWER_POLICY (0xE8; levels 0 AC, 1 DC, 8 the
 * current source), SYSTEM_POWER_CAPABILITIES (0x4C, level 4) and
 * SYSTEM_BATTERY_STATE (0x20, level 5). Returns the NTSTATUS for the level;
 * record bytes in *bytes. */
#define NDIS_NT_POWER_RECORD 0xe8u
uint32_t ndis_nt_power_record(const struct ndis_nt_power_facts *,uint32_t level,uint8_t out[NDIS_NT_POWER_RECORD],uint32_t *bytes);
/* \\Device\\PhysicalMemory views (lead decision 2026-11-27, round 11): the
 * isolated host maps what a driver legitimately maps: firmware pages (BIOS
 * area, E820 ACPI/NVS and the firmware reserved tail; acpi_firmware_extent),
 * read-only; the driver's own pool and common buffers (its pool runs),
 * write-back; its own device's memory BARs, with the BAR grant's cache
 * attributes. Every other range is refused and recorded (driver, range). */
/* fx-ndis round 22: completion walks in progress at once (each a nesting
 * level of the host's callbacks). */
#define NDIS_NT_COMPLETING 4u
#define NDIS_NT_SECTIONS 4u
#define NDIS_NT_VIEWS 8u
#define NDIS_NT_VIEW_BASE 0xb0000000u /* above BAR views, below the kernel */
#define NDIS_NT_VIEW_SPACE (64u*1024u*1024u)
enum ndis_nt_view_kind { NDIS_NT_VIEW_NONE=0, NDIS_NT_VIEW_FIRMWARE=1, NDIS_NT_VIEW_POOL=2, NDIS_NT_VIEW_BAR=3 };
/* fx-ndis round 23: DMA adapters (IoGetDmaAdapter), scatter/gather lists
 * and keys ZwCreateKey created that hold no value yet. */
#define NDIS_NT_DMA_ADAPTERS 4u
#define NDIS_NT_CREATED_KEYS 8u
#define NDIS_NT_QUERIES 2u
enum { NDIS_CONFIG_KEY_EXISTS=0, NDIS_CONFIG_KEY_TRANSIENT=1, NDIS_CONFIG_KEY_MARK=2 };
/* nvnetbus.sys (round 23): driver and device objects, device interfaces. */
#define NDIS_NT_DRIVERS 4u
#define NDIS_NT_DEVICES 8u
#define NDIS_NT_INTERFACES 4u
#define NDIS_NT_DRIVER_OBJECT 0xa8u
#define NDIS_NT_DEVOBJ_EXTENSION 0x2cu
/* KINTERRUPT (x86, NT 5: ReactOS sdk/include/ndk/ketypes.h with
 * DISPATCH_LENGTH 106) and the DMA records. */
#define NDIS_NT_KINTERRUPT 0x1e4u
#define NDIS_NT_INTERRUPTS 4u
#define NDIS_NT_DMA_ADAPTER 16u
#define NDIS_NT_DMA_OPERATIONS 0x34u
struct ndis_nt_services {
    struct ndis_nt_runtime *runtime;
    void *context;
    uint32_t (*port)(void *,uint32_t port,unsigned width,bool write,uint32_t value,bool *ok);
    bool (*mmio)(void *,uint32_t address,unsigned width,uint32_t value);
    int (*stall)(void *,uint32_t us);
    /* Optional: cached provider facts; absent means no provider, mains power. */
    bool (*power)(void *,struct ndis_nt_power_facts *);
    /* Optional: the class of a physical range outside the host's pool:
     * NDIS_NT_VIEW_FIRMWARE, NDIS_NT_VIEW_BAR (inside one admitted memory BAR
     * of this adapter) or NDIS_NT_VIEW_NONE. */
    unsigned (*classify)(void *,uint32_t physical,uint32_t bytes);
    /* Optional: install (map) or revoke a user view of `kind` at va,
     * writable only when `write` (never for firmware); 0 on success. */
    int (*install)(void *,unsigned kind,uint32_t physical,uint32_t bytes,uint32_t va,bool write,bool map);
    /* Optional: record a refused view (driver, range, access) in the log. */
    void (*refused)(void *,uint32_t physical,uint32_t bytes,bool write);
    struct { uint32_t value,access; bool live; } section[NDIS_NT_SECTIONS];
    struct { uint32_t va,physical,bytes,run; uint8_t kind; bool write,live; } view[NDIS_NT_VIEWS];
    struct ndis_nt_file file[NDIS_NT_OBJECTS]; /* installer-owned immutable names */
    struct { uint32_t value,share,access;unsigned file;bool live; } handle[NDIS_NT_OBJECTS];
    struct ndis_nt_irp irp[NDIS_NT_OBJECTS];
    uint32_t next_handle;
    /* fx-ndis round 19: the user address of the NT veneer table (lookaside
     * lists default to its ExAllocatePoolWithTag/ExFreePool entries), the
     * KeTickCount KSYSTEM_TIME (0: the monotonic clock), and the optional
     * DbgPrint sink (one sanitised line). */
    uint32_t veneer_base,tick_address;
    void (*debug)(void *,const char *text);
    unsigned debug_lines;
    /* fx-ndis round 20: the adapter's PCI configuration space for the PCI
     * PDO's IRP_MN_READ_CONFIG/IRP_MN_WRITE_CONFIG (bytes transferred), and
     * the IRPs IoBuildSynchronousFsdRequest built (pool records). */
    unsigned (*pci)(void *,bool write,unsigned offset,void *,unsigned bytes);
    /* Round 21: IoAllocateIrp IRPs (allocated: the driver frees them) and
     * IoBuildDeviceIoControlRequest's (the system buffer and output MDL the
     * I/O manager releases at completion). */
    /* Round 23: power, a PoRequestPowerIrp IRP: its CompletionFunction, the
     * record of its location n+1 (DeviceObject, MinorFunction, PowerState,
     * Context), the top device referenced, the location of the top driver. */
    struct { uint32_t address,event,iosb,system,system_bytes,mdl;bool live,allocated,input;
             uint32_t power_routine,power_top;uint8_t power_location;bool power; } built[NDIS_NT_OBJECTS];
    /* fx-ndis round 20: ZwOpenKey/ZwQueryValueKey serve the installed
     * package's service view (HKLM\System\CurrentControlSet\Services\
     * <service>, the "service/" values; docs/design/ndis-miniport-host-
     * contract.md ND11). Open keys: the path below the service key. */
    const struct ndp_manifest *parameters;
    struct { uint32_t value;char path[128];bool live; } key[NDIS_NT_OBJECTS];
    /* MmAllocateContiguousMemorySpecifyCache blocks, pinned for device
     * access as NdisMAllocateSharedMemory pins its common buffers. */
    struct { struct mm_pin pin;uint32_t address,bytes;bool live; } contiguous[NDIS_NT_OBJECTS];
    /* The I/O manager's cancel spin lock: held only while it calls a cancel
     * routine, with the IRQL to restore (CiukiOS cancels no driver IRP yet). */
    bool cancel_lock;
    /* fx-ndis round 21: the PCI location IoGetDeviceProperty reports; the
     * OBJECT_TYPE IoFileObjectType points at (0: none); FILE_OBJECTs of the
     * host's ZwOpenFile handles and the file-system device they lie on;
     * PnP notification registrations; error-log entries not yet written. */
    uint8_t pci_bus,pci_slot,pci_function;
    uint32_t file_type,fs_device;
    struct { uint32_t address,references,handle;bool live; } file_object[NDIS_NT_OBJECTS];
    struct { uint32_t entry,category,callback,context;bool live; } pnp[NDIS_NT_OBJECTS];
    struct { uint32_t address;bool live; } error_log[NDIS_NT_OBJECTS];
    /* fx-ndis round 22: IRPs whose IofCompleteRequest walk is calling a
     * driver completion routine (nested walks are other IRPs): the IRP, the
     * status IofCallDriver returns, the CurrentLocation the walk resumes at
     * and the error code it carries. */
    struct { uint32_t irp,status,error;uint8_t location;bool live,call,power_call,request; } completing[NDIS_NT_COMPLETING];
    /* fx-ndis round 23. connect: bind (install) or release a KSERVICE_ROUTINE
     * on the host's interrupt line: Routine(Interrupt, Context) at DIRQL,
     * its BOOLEAN result the recognition; ShareVector and Mode (latched)
     * decide whether it may chain with routines already connected; nonzero
     * on success (absent: IoConnectInterrupt fails). irq_line: the adapter's
     * line (the HAL translates it to vector 0x30+line at IRQL 27-line).
     * Round 24 (lead decision 2): up to NDIS_NT_INTERRUPTS objects, chained
     * by the native owner as Windows chains them. */
    int (*connect)(void *,bool install,uint32_t routine,uint32_t context,uint32_t object,bool shared,bool latched);
    uint8_t irq_line;
    struct { uint32_t address;bool live; } interrupt[NDIS_NT_INTERRUPTS];
    /* DMA adapters: the DMA_ADAPTER record, map registers per channel, the
     * device description's Master/ScatterGather, an adapter channel held by
     * an ExecutionRoutine that returned KeepObject. One DMA_OPERATIONS table
     * per host (host pool). Scatter/gather lists in pool. */
    struct ndis_nt_dma { uint32_t address,map_registers;bool live,master,scatter,channel; } dma[NDIS_NT_DMA_ADAPTERS];
    uint32_t dma_operations;
    struct { uint32_t address,adapter;bool live; } sg[NDIS_NT_OBJECTS];
    /* AllocateAdapterChannel (kind 1) / GetScatterGatherList (kind 2) calls
     * into the driver's ExecutionRoutine in progress (loop identity 1 + index). */
    struct ndis_nt_dma_call { uint32_t adapter,list;uint8_t kind;bool live; } dma_call[NDIS_NT_COMPLETING];
    /* RtlQueryRegistryValues in progress (nesting: a QueryRoutine may query
     * again): top and current key paths, the table and its position (entry,
     * enumerated value, REG_MULTI_SZ unit, DIRECT EntryContext), the pool
     * block of a routine call (loop identity 1 + index). */
    struct { char top[128],current[128];uint32_t table,entry,context,value,piece,scratch,direct;
             bool live,call,started,enumerate,novalue; } query[NDIS_NT_QUERIES];
    /* ZwCreateKey/ZwSetValueKey: the package's written-value store (the one
     * NdisWriteConfiguration uses; keys "service/<path>"), and keys created
     * this host lifetime that hold no value yet (path below the service key). */
    uint32_t (*config_write)(void *,const char *key,const char *name,uint32_t type,uint32_t bytes,
                             int (*fill)(void *,uint8_t *,uint32_t),void *fill_context);
    int (*config_value)(void *,unsigned index,struct ndp_value_view *out);
    /* fx-ndis round 24 (lead decision 1): volatile keys of the store (key
     * "service/<path>"), optional: NDIS_CONFIG_KEY_EXISTS (a volatile key is
     * this key or lies below it), NDIS_CONFIG_KEY_TRANSIENT (the key or an
     * ancestor is volatile), NDIS_CONFIG_KEY_MARK (record a volatile key; 0
     * when the store is full). */
    int (*config_key)(void *,const char *key,unsigned op);
    struct { char path[128];bool live; } created[NDIS_NT_CREATED_KEYS];
    /* nvnetbus.sys: the DRIVER_OBJECTs the host made for its images
     * (ndis_nt_driver_object), the DEVICE_OBJECTs drivers created (host pool:
     * object, extension, DEVOBJ_EXTENSION), their power states
     * (PoSetPowerState: [0] system, [1] device), device interfaces, the
     * IoInvalidateDeviceRelations requests the PnP model owes (bit per
     * DEVICE_RELATION_TYPE; invalidate, optional, is told at once), and the
     * IRPs whose dispatch routine runs (request: a PoRequestPowerIrp, which
     * returns STATUS_PENDING). */
    uint32_t driver[NDIS_NT_DRIVERS];
    struct ndis_nt_device { uint32_t address,driver;uint32_t power[2];bool live,delete_pending; } device[NDIS_NT_DEVICES];
    uint32_t pdo_power[2];
    struct { uint32_t pdo,link;uint8_t guid[16];bool live,enabled; } interface[NDIS_NT_INTERFACES];
    /* fx-ndis round 24 (lead decision 4): the PCI PDO's place in the PnP
     * tree for its device instance path, optional: the parent devnode's
     * instance path (ANSI, the root PCI bus or the bridge above), its Level,
     * and the PCI bus driver's BusQueryInstanceID; 0 when unknown (then the
     * root PCI bus of an ACPI machine, ACPI\PNP0A03\0 at level 3, and the
     * device's own device/function). */
    int (*pnp_instance)(void *,char *parent,unsigned parent_cap,uint8_t *level,char *instance,unsigned instance_cap);
    uint32_t relations;
    void (*invalidate)(void *,uint32_t device,uint32_t type);
    struct { uint32_t irp;bool live,request; } dispatching[NDIS_NT_COMPLETING];
    /* IoCancelIrp calls in progress (the driver's cancel routine runs). */
    struct { uint32_t irp;bool live; } cancel_call[NDIS_NT_COMPLETING];
};
/* Round 23: a DRIVER_OBJECT the host made (pool) joins the host's drivers:
 * its devices may be created, attached and called. 0 when full or invalid. */
int ndis_nt_driver_object(struct ndis_nt_services *,uint32_t address);
/* Round 24: RtlComputeCrc32(0, the UTF-16LE form of an ASCII instance path). */
uint32_t ndis_nt_pnp_crc32(const char *text);
/* WDM layouts (x86) the round 20 IRP model uses. */
#define NDIS_NT_DEVICE_OBJECT 0xb8u
#define NDIS_NT_IRP 0x70u
#define NDIS_NT_STACK_LOCATION 0x24u
/* A DEVICE_OBJECT record in pool: Type 3, Size, StackSize, DeviceType,
 * Flags, AttachedDevice. */
void ndis_nt_device_object(uint8_t out[NDIS_NT_DEVICE_OBJECT],uint8_t stack_size,uint32_t type,uint32_t flags,uint32_t attached);
/* Emit exact x86 calling-convention veneers, never kernel function addresses.
 * Page is sealed by the allocator after emission. */
int ndis_nt_veneers(void *page,uint32_t bytes,uint32_t base,uint32_t tick_address,
                     struct ndis_user_export *,unsigned capacity,unsigned *count);
uint64_t ndis_nt_service(struct ndis_nt_services *,uint32_t operation,uint32_t arguments);
/* fx-ndis round 24: _except_handler3's veneer at a veneer base; callback-loop operations. */
uint32_t ndis_nt_seh_handler(uint32_t base);
bool ndis_nt_loop_operation(uint32_t operation);
/* Upper-edge producer only: already resident IRP/IoStatus view with no
 * lower-device stack or completion-routine chain. Arbitrary driver IRPs refuse. */
int ndis_nt_irp_register(struct ndis_nt_services *,uint32_t address,uint32_t status_address,
                         uint32_t maximum_information,void *,void (*complete)(void *,int32_t,uint32_t));
void ndis_nt_services_stop(struct ndis_nt_services *);
#endif
