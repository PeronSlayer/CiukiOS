/* Process-local NT/HAL veneer and validated scalar service. GPL-2.0-only */
#ifndef CIUKI_NDIS_NT_SERVICES_H
#define CIUKI_NDIS_NT_SERVICES_H
#include "nt_runtime.h"
#include <ciuki/abi.h>
struct ndis_user_export;
struct ndp_manifest;
struct ndp_value_view;
struct ndis_isa_identity;
struct ndis_cm_assignment;
/* 199 slots (177 functions; the second slots of memcpy, memmove and
 * RtlCompareMemory; slots 3, 101 and 114, which IofCompleteRequest,
 * IofCallDriver and IoCancelIrp left for their loops; eight callback loops
 * of three slots each; round 26: IopInvalidDeviceRequest), KeTickCount and
 * IoFileObjectType (round 23). */
#define NDIS_NT_EXPORTS 201u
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
/* fx-ndis round 30 (lead decision 5): the host's device-object index. The
 * objects are host-pool memory (IoCreateDevice answers
 * STATUS_INSUFFICIENT_RESOURCES when the pool or this index is full); 64
 * entries of 24 bytes index far more devices than one PCI function's host
 * and its bus children create, so the bus's children are bounded by memory
 * in practice. Was 8 (rounds 21-29). */
#define NDIS_NT_DEVICES 64u
#define NDIS_NT_INTERFACES 4u
#define NDIS_NT_DRIVER_OBJECT 0xa8u
#define NDIS_NT_DEVOBJ_EXTENSION 0x2cu
/* KINTERRUPT (x86, NT 5: ReactOS sdk/include/ndk/ketypes.h with
 * DISPATCH_LENGTH 106) and the DMA records. */
#define NDIS_NT_KINTERRUPT 0x1e4u
#define NDIS_NT_INTERRUPTS 4u
#define NDIS_NT_DMA_ADAPTER 16u
#define NDIS_NT_DMA_OPERATIONS 0x34u
/* fx-ndis round 31 (lead decision 4): NdisMRegisterDevice control devices
 * per host, their open FILE_OBJECTs, the device-name bytes kept (ASCII, NUL
 * included), IRP_MJ_MAXIMUM_FUNCTION+1 dispatch entries, and the largest
 * input or output buffer of one I/O control request. */
#define NDIS_NT_CONTROLS 4u
#define NDIS_NT_CONTROL_OPENS 16u
#define NDIS_NT_CONTROL_NAME 64u
#define NDIS_NT_CONTROL_MAJORS 28u
#define NDIS_NT_CONTROL_BUFFER 65536u
/* fx-ndis round 32 (lead decision 2): I/O requests on this host's control
 * devices in progress at once (pended ones included; Windows bounds them
 * only by pool: beyond this the I/O manager's IRP allocation fails,
 * STATUS_INSUFFICIENT_RESOURCES). */
#define NDIS_NT_CONTROL_CALLS 16u
/* fx-ndis round 27: UTF-16 units of a child's device text (bus.h NDIS_BUS_TEXT). */
#define NDIS_NT_CHILD_TEXT 128u
/* fx-ndis round 32 (agent H): team members' own PCI PDOs per host. */
#define NDIS_NT_MEMBER_PDOS 4u
/* fx-ndis round 32 (agent H): BusRelations invalidations kept by device. */
#define NDIS_NT_INVALIDATED 8u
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
             uint32_t power_routine,power_top;uint8_t power_location;bool power,pnp,control; } built[NDIS_NT_OBJECTS];
    /* fx-ndis round 20: ZwOpenKey/ZwQueryValueKey serve the installed
     * package's service view (HKLM\System\CurrentControlSet\Services\
     * <service>, the "service/" values; docs/design/ndis-miniport-host-
     * contract.md ND11). Open keys: the path below the service key. */
    const struct ndp_manifest *parameters;
    struct { uint32_t value,access;char path[128];bool live; } key[NDIS_NT_OBJECTS];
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
    const struct ndis_isa_identity *isa;
    const struct ndis_cm_assignment *isa_resources;
    uint32_t file_type,fs_device;
    struct { uint32_t address,references,handle;bool live; } file_object[NDIS_NT_OBJECTS];
    /* fx-ndis round 32 (agent G): the key objects (CM_KEY_BODY) behind the
     * host's ZwOpenKey/ZwCreateKey handles, made at the first
     * ObReferenceObjectByHandle; closed: its handle went (ZwClose), the
     * body stays while references remain (ObfDereferenceObject frees it). */
    struct { uint32_t address,references,handle;bool live,closed; } key_object[NDIS_NT_OBJECTS];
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
    /* fx-ndis round 27: the WDM bus package whose driver runs in this host
     * below the NDIS package (parameters): its service key is the second
     * registry view (ZwOpenKey on the bus driver's RegistryPath). NULL when
     * the host's own package is the bus package or there is no bus. */
    const struct ndp_manifest *bus_parameters;
    /* fx-ndis round 33 (decision 4a, agent C): the service keys of the
     * host's other miniport drivers (team members of another service): view
     * d is ZwOpenKey on that driver's RegistryPath, its package's "service/"
     * values (its INF's), and what it writes there lives under prefix
     * ("@<bus>:<dev>.<fn>/service/": the first member's own record,
     * native.h NDIS_CONFIG_PART_MEMBER, stored there as "service/<path>", the
     * keys that device's own host uses). Unused entries: parameters NULL. */
#define NDIS_NT_MEMBER_SERVICES 7u
    struct { const struct ndp_manifest *parameters;char prefix[24]; } member_service[NDIS_NT_MEMBER_SERVICES];
    /* fx-ndis round 27: the bus child NDIS's FDO is attached to (set by the
     * bus host's AddDevice, cleared when NDIS leaves its stack), for
     * IoGetDeviceProperty on that PDO: the IDs (ASCII, multi-sz lists), the
     * device texts (UTF-16), the boot configuration, PNP_BUS_INFORMATION
     * (bus_info: GUID, LegacyBusType, BusNumber), the capabilities' Address
     * and flags, and the installed child package's name and class (ANSI;
     * NULL before installed.c sets them). Pointers into the host's records. */
    struct {
        uint32_t pdo;
        const char *device_id,*hardware,*compatible,*name,*class_name,*class_guid;
        const uint16_t *description,*location;
        const uint8_t *boot,*bus_guid;
        uint32_t boot_bytes,legacy_bus,bus_number,address,capabilities;
        bool bus_info,address_ok;
    } child;
    struct { uint32_t pdo,link;uint8_t guid[16];bool live,enabled; } interface[NDIS_NT_INTERFACES];
    /* fx-ndis round 24 (lead decision 4): the PCI PDO's place in the PnP
     * tree for its device instance path, optional: the parent devnode's
     * instance path (ANSI, the root PCI bus or the bridge above), its Level,
     * and the PCI bus driver's BusQueryInstanceID; 0 when unknown (then the
     * root PCI bus of an ACPI machine, ACPI\PNP0A03\0 at level 3, and the
     * device's own device/function). */
    int (*pnp_instance)(void *,char *parent,unsigned parent_cap,uint8_t *level,char *instance,unsigned instance_cap);
    uint32_t relations;
    /* fx-ndis round 32 (agent H, C's item 5): the devices whose
     * BusRelations a driver invalidated since the last query
     * (IoInvalidateDeviceRelations' DeviceObject, the bus's PDO), so the
     * PnP model queries those buses only, as Windows' PnP manager
     * enumerates the devnode named (ReactOS 0.4.15 pnpmgr.c
     * IoInvalidateDeviceRelations: PiQueueDeviceAction(DeviceObject,
     * PiActionEnumDeviceTree)); relations_all when more were named than kept. */
    uint32_t relations_device[NDIS_NT_INVALIDATED];
    unsigned relations_devices;
    bool relations_all;
    void (*invalidate)(void *,uint32_t device,uint32_t type);
    struct { uint32_t irp;bool live,request; } dispatching[NDIS_NT_COMPLETING];
    /* IoCancelIrp calls in progress (the driver's cancel routine runs). */
    struct { uint32_t irp;bool live; } cancel_call[NDIS_NT_COMPLETING];
    /* fx-ndis round 25: the PnP manager's synchronous IRP in progress
     * (ndis_nt_pnp_begin): its IRP, the referenced top of the stack, and the
     * IoStatusBlock the completion wrote (done). */
    struct { uint32_t irp,top,status,information;bool live,done; } pnp_call;
    /* fx-ndis round 31 (lead decision 4): NdisMRegisterDevice's stand-alone
     * control devices (ndis_nt_control_register below), the FILE_OBJECTs of
     * their opens and the one I/O request in progress per host. */
    struct ndis_nt_control {
        uint32_t device,block,driver,symbolic;
        uint32_t major[NDIS_NT_CONTROL_MAJORS];          /* the kernel's copy of MajorFunctions[] */
        char device_name[NDIS_NT_CONTROL_NAME],link[NDIS_NT_CONTROL_NAME];
        bool live,reachable,deleted;   /* deleted: deregistered, the device waits for its last close */
    } control[NDIS_NT_CONTROLS];
    struct { uint32_t file,security;uint8_t control;bool live; } control_open[NDIS_NT_CONTROL_OPENS];
    /* Round 32: every request in progress (one per IRP; a pended one stays
     * until the driver completes it), and the I/O manager's IoCancelIrp of
     * one (cancel: its cancel routine queued as cancel_token). */
    struct ndis_nt_control_call {
        uint32_t irp,status,information,system,stage,mdl,input_bytes,output_bytes,cancel_token;
        unsigned open;uint8_t control,major,method;
        bool live,done,dispatched,cancel;
    } control_call[NDIS_NT_CONTROL_CALLS];
    /* Optional: another host already holds this \\.\ name (the kernel's
     * global namespace of control devices; installed hosts). */
    bool (*link_taken)(void *,const char *leaf);
    /* fx-ndis round 32 (agent H, teams): each team member's own PCI PDO
     * (the one NdisMGetDeviceProperty gives it), as Windows gives every
     * adapter its own device stack: IRP_MN_READ_CONFIG/WRITE_CONFIG,
     * QUERY_CAPABILITIES, IoGetDeviceProperty and PoSetPowerState answer
     * for that member's function; member_pci moves its configuration bytes
     * under the host's rules (native.c ndis_native_member_pci). */
    struct { uint32_t pdo,power[2];uint8_t bus,slot,function,index;bool live; } member_pdo[NDIS_NT_MEMBER_PDOS];
    unsigned (*member_pci)(void *,unsigned index,bool write,unsigned offset,void *,unsigned bytes);
};
/* fx-ndis round 32 (agent H): records member index's PDO (bus/slot/function
 * of its function); 1 recorded, 0 when the table is full or pdo is 0. */
int ndis_nt_member_pdo(struct ndis_nt_services *,uint32_t pdo,unsigned index,uint8_t bus,uint8_t slot,uint8_t function);
/* fx-ndis round 25: the PnP manager of a bus-driver host (ReactOS 0.4.15
 * ntoskrnl/io/iomgr/driver.c IopInitializeDriverModule, io/pnpmgr/pnpirp.c
 * IopSynchronousCall, devaction.c PiEnumerateDevice/IopValidateID).
 *
 * ndis_nt_driver_create: a DRIVER_OBJECT (Type 4, Size 0xA8) followed by its
 * DRIVER_EXTENSION in pool: DriverStart/DriverSize/DriverInit of the image,
 * DriverExtension->DriverObject, ServiceKeyName (UTF-16, NUL-terminated in a
 * buffer one unit longer), registered as one of the host's drivers. Round
 * 26 (lead decision 1): every MajorFunction entry is the address of the
 * host's IopInvalidDeviceRequest veneer (ndis_nt_invalid_request), as
 * IopInitializeDriverModule stores IopInvalidDeviceRequest; a NULL entry a
 * driver writes itself is still dispatched as that routine by the kernel
 * (Windows would call address 0; here the IRP fails instead). 0 when the
 * pool or the driver table is full.
 *
 * ndis_nt_pnp_begin: IopSynchronousCall's first half for device's stack:
 * IoGetAttachedDeviceReference, an IRP of the top's StackSize with IoStatus
 * STATUS_NOT_SUPPORTED/0, the next location {major, minor, parameters}
 * made current for the top device as IoCallDriver makes it. The top's
 * MajorFunction[major] is returned in *routine with args {top, irp} for the
 * caller to run in the host at PASSIVE_LEVEL; *routine 0 when the kernel
 * answered (the PCI PDO at the top, or a NULL dispatch entry): the IRP is
 * then complete. 0 on a contained fault or when a call is in progress.
 *
 * ndis_nt_pnp_end: the second half once the routine returned `returned`
 * (or with *routine 0, any value): 1 with the result (the routine's status
 * unless STATUS_PENDING, then the IoStatusBlock's; Information always the
 * IoStatusBlock's) and the top dereferenced; 0 while a pending IRP has not
 * completed (the caller waits, bounded); -1 when the routine returned
 * without completing the IRP and without STATUS_PENDING (a driver error
 * Windows leaves undetected; here a contained fault).
 *
 * ndis_nt_pnp_relations: a DEVICE_RELATIONS block a bus driver returned in
 * Information: each object must be a device the host's drivers created
 * (not repeated); it gets DO_BUS_ENUMERATED_DEVICE and keeps the reference
 * the bus driver took (the devnode's); the block is freed (ExFreePool). An
 * Information of 0 is no children. 0 on a contained fault.
 *
 * ndis_nt_pnp_id: an IRP_MN_QUERY_ID string the driver returned (pool,
 * freed here) validated as IopValidateID validates it (at most 200 units
 * per string, characters 0x20-0x7F without ',', ' ' read as '_', at most
 * one '\' in device and hardware/compatible IDs, none in an instance ID,
 * exactly one in a device ID; multi-sz for hardware/compatible IDs) and
 * copied as ASCII (NUL-separated, double-NUL-terminated for multi-sz). 1 on
 * success; 0 when invalid or larger than cap (the buffer is still freed). */
#define NDIS_NT_PNP_DEVICE_ID 0u
#define NDIS_NT_PNP_HARDWARE_IDS 1u
#define NDIS_NT_PNP_COMPATIBLE_IDS 2u
#define NDIS_NT_PNP_INSTANCE_ID 3u
#define NDIS_NT_DRIVER_OBJECT 0xa8u
#define NDIS_NT_DRIVER_EXTENSION 0x14u
uint32_t ndis_nt_driver_create(struct ndis_nt_services *,uint32_t start,uint32_t size,uint32_t init,const char *service);
/* Round 26: the user address of the IopInvalidDeviceRequest veneer (0
 * without a veneer table), and a DRIVER_OBJECT image's 28 MajorFunction
 * entries set to it (the miniport's own object, which the host builds). */
uint32_t ndis_nt_invalid_request(const struct ndis_nt_services *);
void ndis_nt_driver_dispatch_init(const struct ndis_nt_services *,uint8_t object[NDIS_NT_DRIVER_OBJECT]);
int ndis_nt_pnp_begin(struct ndis_nt_services *,uint32_t device,uint8_t major,uint8_t minor,const uint32_t parameters[4],
                      uint32_t *routine,uint32_t args[2]);
int ndis_nt_pnp_end(struct ndis_nt_services *,uint32_t returned,uint32_t *status,uint32_t *information);
/* Round 30: the number of objects a DEVICE_RELATIONS reports (0 for none),
 * read before the caller sizes its copy; 0 when unreadable or larger than
 * the host can hold. */
int ndis_nt_pnp_relations_count(struct ndis_nt_services *,uint32_t information,unsigned *count);
int ndis_nt_pnp_relations(struct ndis_nt_services *,uint32_t information,uint32_t *out,unsigned capacity,unsigned *count);
int ndis_nt_pnp_id(struct ndis_nt_services *,uint32_t information,unsigned type,char *out,unsigned capacity);
/* Round 26: a block a driver returned in IoStatus.Information (a device
 * text, PNP_BUS_INFORMATION, CM_RESOURCE_LIST or IO_RESOURCE_REQUIREMENTS_
 * LIST, all from the driver's pool, which the PnP manager frees): 1 with
 * the allocation's bytes copied to out (*bytes); 2 when larger than
 * capacity (freed, nothing copied); 0 on a contained fault (not the start
 * of a driver pool allocation). The block is freed in cases 1 and 2. */
int ndis_nt_pnp_take(struct ndis_nt_services *,uint32_t information,void *out,uint32_t capacity,uint32_t *bytes);
/* The devnode's reference on a child PDO dropped at its removal
 * (ObDereferenceObject; a deletion the bus driver deferred completes). */
int ndis_nt_pnp_release(struct ndis_nt_services *,uint32_t device);
/* The PCI PDO of a bus-driver host, made before the bus driver's AddDevice
 * (as ReactOS drivers/bus/pci/fdo.c makes it: StackSize 1,
 * FILE_DEVICE_BUS_EXTENDER, DO_BUS_ENUMERATED_DEVICE), nothing attached; the
 * existing one when made already. 0 when the pool is full. */
uint32_t ndis_nt_pci_pdo(struct ndis_nt_services *);
/* Bind the miniport to child (a bus-enumerated PDO a host driver created),
 * or with 0 unbind it: NDIS's FDO leaves the child's stack, as NDIS detaches
 * at IRP_MN_REMOVE_DEVICE after halting the miniport. 0 when invalid. */
int ndis_nt_pnp_child_bind(struct ndis_nt_services *,uint32_t child);
/* fx-ndis round 27: bind and attach NDIS's FDO above the child (AddDevice);
 * PnP IRPs sent to the child then pass NDIS's FDO, which forwards them. */
int ndis_nt_pnp_child_attach(struct ndis_nt_services *,uint32_t child);
/* Round 23: a DRIVER_OBJECT the host made (pool) joins the host's drivers:
 * its devices may be created, attached and called. 0 when full or invalid. */
int ndis_nt_driver_object(struct ndis_nt_services *,uint32_t address);
/* fx-ndis round 32 (agent G): a driver's image stays loaded while device
 * objects of the driver exist, as Windows keeps it (ReactOS 0.4.15
 * ntoskrnl/io/iomgr/device.c IoCreateDevice references the DRIVER_OBJECT,
 * IopDeleteDevice dereferences it; driver.c IopDeleteDriver calls
 * MmUnloadSystemImage at the driver object's last reference; IopUnloadDriver
 * does not call DriverUnload while one of its devices is referenced or has a
 * device attached, marking the devices DOE_UNLOAD_PENDING).
 * ndis_nt_driver_devices: the driver's device objects still allocated
 * (deletion-pending ones included); busy: only those referenced
 * (ReferenceCount) or with a device attached above them.
 * ndis_nt_driver_forget: the DRIVER_OBJECT leaves the host's drivers (its
 * image is unloaded, IopDeleteDriver); 0 while it still has devices.
 * ndis_nt_pending_operations: nt_runtime.h ndis_nt_pending_in, and the
 * host's IoRegisterPlugPlayNotification entries whose callback lies in the
 * range. */
unsigned ndis_nt_driver_devices(struct ndis_nt_services *,uint32_t driver,bool busy);
int ndis_nt_driver_forget(struct ndis_nt_services *,uint32_t driver);
int ndis_nt_pending_operations(struct ndis_nt_services *,uint32_t base,uint32_t bytes,const char **what,uint32_t *address);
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
/* ---- fx-ndis round 31 (lead decision 4): NdisMRegisterDevice ----------
 * ReactOS 0.4.15 drivers/network/ndis/ndis/miniport.c NdisMRegisterDevice /
 * NdisMDeregisterDevice / NdisGenericIrpHandler; Microsoft
 * "NdisMRegisterDevice", "NdisMDeregisterDevice", "IRP_MJ_CREATE",
 * "IRP_MJ_DEVICE_CONTROL", "IRP_MJ_CLEANUP", "IRP_MJ_CLOSE", "Buffer
 * Descriptions for I/O Control Codes" (docs/design/ndis-user-host.md,
 * "Round 31: NdisMRegisterDevice").
 *
 * ndis_nt_control_register: IoCreateDevice(driver, sizeof(NDIS_M_DEVICE_
 * BLOCK), DeviceName, FILE_DEVICE_NETWORK, 0, FALSE), then
 * IoCreateSymbolicLink(SymbolicName, DeviceName); the extension is the
 * NDIS_M_DEVICE_BLOCK {DeviceObject, SymbolicName, MajorFunction[28]} and
 * the kernel keeps its own copy of the 28 entries, which dispatch IRPs as
 * NdisGenericIrpHandler does (a NULL entry: STATUS_INVALID_DEVICE_REQUEST).
 * DO_DEVICE_INITIALIZING is cleared. driver: the DRIVER_OBJECT the host
 * made for the caller's wrapper (joins the host's drivers). A symbolic name
 * \DosDevices\X, \??\X, \GLOBAL??\X or \DosDevices\Global\X (X printable
 * ASCII without '\', at most 63 bytes) is reachable from user space as
 * \\.\X; any other name is recorded, not reachable (no Win32 path names
 * it). A device or link name the host (or, through link_taken, another
 * host) already holds: STATUS_OBJECT_NAME_COLLISION; table or pool full:
 * STATUS_INSUFFICIENT_RESOURCES. Returns the NTSTATUS; on success *device
 * and *handle (the block). A contained fault returns NDIS_NT_INVALID.
 *
 * ndis_nt_control_deregister: IoDeleteDevice and IoDeleteSymbolicLink; the
 * link goes at once, the device when its last open is closed (IoDeleteDevice
 * with references). NDIS_STATUS_FAILURE (0xc0000001) for an unknown handle.
 *
 * ndis_nt_control_find: the control index of a reachable name (case-
 * insensitive), -1 when none.
 *
 * ndis_nt_control_begin / _end: one I/O request on control device
 * request->control, as the I/O manager sends it for CreateFile (IRP_MJ_CREATE
 * with a new FILE_OBJECT and IO_SECURITY_CONTEXT, Options FILE_OPEN with
 * FILE_NON_DIRECTORY_FILE|FILE_SYNCHRONOUS_IO_NONALERT), DeviceIoControl
 * (IRP_MJ_DEVICE_CONTROL by the code's TransferType: METHOD_BUFFERED one
 * SystemBuffer of the larger length holding the input, output copied back
 * for Information bytes unless NT_ERROR; METHOD_IN_DIRECT / OUT_DIRECT the
 * input in SystemBuffer and the output buffer described by an MDL, written
 * back whole for OUT_DIRECT; METHOD_NEITHER Type3InputBuffer and UserBuffer,
 * the output written back whole) and CloseHandle (IRP_MJ_CLEANUP, then
 * IRP_MJ_CLOSE, after which the FILE_OBJECT and the device reference go).
 * The caller's buffers are staged in host pool (the host is another address
 * space; Windows maps the caller's pages), at most NDIS_NT_CONTROL_BUFFER
 * bytes each. begin returns 1 with the request's *call slot and *routine
 * (the dispatch routine, args {DeviceObject, Irp}, run in the host at
 * PASSIVE_LEVEL) or *routine 0 when the kernel answered (NULL entry, pool
 * exhausted); *open is the new open's index for IRP_MJ_CREATE. 0: a
 * contained fault or an invalid request; 2: every call slot is in use
 * (nothing was allocated: the caller answers STATUS_INSUFFICIENT_RESOURCES,
 * as a failed IRP allocation). end: 1 done (status, Information, output
 * bytes copied to output[0..output_bytes), the call slot freed; output may
 * be NULL with capacity 0 to discard them), 0 while a pending IRP is not
 * complete, -1 when the routine returned without STATUS_PENDING and without
 * completing the IRP (a contained fault).
 *
 * fx-ndis round 32 (lead decision 2): several requests per host, a pended
 * IRP without a time bound. done: 1 once the IRP completed (IoStatus
 * recorded), 0 while it is pending, -1 for a free slot. cancel: the I/O
 * manager's IoCancelIrp of the request (NtCancelIoFile, IoCancelThreadIo:
 * ReactOS 0.4.15 ntoskrnl/io/iomgr/irp.c and file.c raise to APC_LEVEL
 * first): Irp->Cancel set and CancelRoutine exchanged with NULL; with a
 * routine, CancelIrql = APC_LEVEL and 1 with *routine and args {the
 * current location's DeviceObject, Irp} for the caller to queue at
 * PASSIVE_LEVEL, then cancel_queued(token) so the call starts holding the
 * cancel spin lock at DISPATCH_LEVEL (nt_runtime.h ndis_nt_call_raised);
 * cancel_end once it returned: 1, or -1 (a contained fault) when the routine
 * kept the lock or started without it. 0: nothing to call (the IRP already
 * completed, or no cancel routine: Cancel stays set, IoCancelIrp's FALSE);
 * 2: the cancel spin lock is held right now (the host is inside a cancel
 * section; retry); -1: a contained fault. */
struct ndis_nt_control_request {
    uint8_t major;                 /* IRP_MJ_CREATE (0), CLOSE (2), DEVICE_CONTROL (0x0e), CLEANUP (0x12) */
    unsigned control,open;         /* control: for CREATE; open: for the others */
    uint32_t access,share,code;
    const void *input;uint32_t input_bytes;
    const void *output;uint32_t output_bytes;   /* the caller's output buffer as it is now (direct, neither) */
    bool overlapped;               /* round 32, CREATE: FILE_FLAG_OVERLAPPED (no FO_SYNCHRONOUS_IO) */
};
#define NDIS_NT_IRP_MJ_CREATE 0x00u
#define NDIS_NT_IRP_MJ_CLOSE 0x02u
#define NDIS_NT_IRP_MJ_DEVICE_CONTROL 0x0eu
#define NDIS_NT_IRP_MJ_CLEANUP 0x12u
#define NDIS_NT_DEVICE_BLOCK (8u+NDIS_NT_CONTROL_MAJORS*4u)
uint32_t ndis_nt_control_register(struct ndis_nt_services *,uint32_t driver,uint32_t device_name,uint32_t symbolic_name,
                                  uint32_t majors,uint32_t *device,uint32_t *handle);
uint32_t ndis_nt_control_deregister(struct ndis_nt_services *,uint32_t handle);
int ndis_nt_control_find(const struct ndis_nt_services *,const char *leaf);
int ndis_nt_control_begin(struct ndis_nt_services *,const struct ndis_nt_control_request *,unsigned *open,
                          unsigned *call,uint32_t *routine,uint32_t args[2]);
int ndis_nt_control_end(struct ndis_nt_services *,unsigned call,uint32_t returned,uint32_t *status,uint32_t *information,
                        void *output,uint32_t output_capacity,uint32_t *output_bytes);
int ndis_nt_control_done(const struct ndis_nt_services *,unsigned call);
int ndis_nt_control_cancel(struct ndis_nt_services *,unsigned call,uint32_t *routine,uint32_t args[2]);
int ndis_nt_control_cancel_queued(struct ndis_nt_services *,unsigned call,uint32_t token);
int ndis_nt_control_cancel_end(struct ndis_nt_services *,unsigned call);
/* The opens still live on control (for its device's teardown accounting). */
unsigned ndis_nt_control_opens(const struct ndis_nt_services *,unsigned control);
#endif
