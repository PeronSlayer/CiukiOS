/* Process-local NT/HAL veneer and validated scalar service. GPL-2.0-only */
#ifndef CIUKI_NDIS_NT_SERVICES_H
#define CIUKI_NDIS_NT_SERVICES_H
#include "nt_runtime.h"
#include <ciuki/abi.h>
struct ndis_user_export;
struct ndp_manifest;
/* 151 slots (142 functions; the second slots of memcpy, memmove and
 * RtlCompareMemory; slots 3 and 101, which IofCompleteRequest and
 * IofCallDriver left for their completion loops, each of three slots),
 * KeTickCount and IoFileObjectType (fx-ndis round 22). */
#define NDIS_NT_EXPORTS 153u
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
    struct { uint32_t address,event,iosb,system,system_bytes,mdl;bool live,allocated,input; } built[NDIS_NT_OBJECTS];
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
    struct { uint32_t irp,status,error;uint8_t location;bool live,call; } completing[NDIS_NT_COMPLETING];
};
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
/* Upper-edge producer only: already resident IRP/IoStatus view with no
 * lower-device stack or completion-routine chain. Arbitrary driver IRPs refuse. */
int ndis_nt_irp_register(struct ndis_nt_services *,uint32_t address,uint32_t status_address,
                         uint32_t maximum_information,void *,void (*complete)(void *,int32_t,uint32_t));
void ndis_nt_services_stop(struct ndis_nt_services *);
#endif
