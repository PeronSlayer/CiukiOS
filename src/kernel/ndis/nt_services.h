/* Process-local NT/HAL veneer and validated scalar service. GPL-2.0-only */
#ifndef CIUKI_NDIS_NT_SERVICES_H
#define CIUKI_NDIS_NT_SERVICES_H
#include "nt_runtime.h"
struct ndis_user_export;
#define NDIS_NT_EXPORTS 54u /* 53 functions and KeTickCount */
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
};
/* Windows records: SYSTEM_POWER_CAPABILITIES (0x4C) and SYSTEM_BATTERY_STATE
 * (0x20). Returns the NTSTATUS for the level; record bytes in *bytes. */
uint32_t ndis_nt_power_record(const struct ndis_nt_power_facts *,uint32_t level,uint8_t out[0x4c],uint32_t *bytes);
/* \\Device\\PhysicalMemory: read-only views of firmware pages (BIOS area,
 * E820 ACPI/NVS and the firmware reserved tail; acpi_firmware_extent). */
#define NDIS_NT_SECTIONS 4u
#define NDIS_NT_VIEWS 4u
#define NDIS_NT_VIEW_LIMIT (128u*1024u)
#define NDIS_NT_VIEW_BASE 0xb0000000u /* above BAR views, below the kernel */
struct ndis_nt_services {
    struct ndis_nt_runtime *runtime;
    void *context;
    uint32_t (*port)(void *,uint32_t port,unsigned width,bool write,uint32_t value,bool *ok);
    bool (*mmio)(void *,uint32_t address,unsigned width,uint32_t value);
    int (*stall)(void *,uint32_t us);
    /* Optional: cached provider facts; absent means no provider, mains power. */
    bool (*power)(void *,struct ndis_nt_power_facts *);
    /* Optional: install (map) or revoke a read-only user view of firmware
     * pages at va. Non-firmware ranges refuse; 0 on success. */
    int (*firmware)(void *,uint32_t physical,uint32_t bytes,uint32_t va,bool map);
    struct { uint32_t value,access; bool live; } section[NDIS_NT_SECTIONS];
    struct { uint32_t va,physical,bytes; bool live; } view[NDIS_NT_VIEWS];
    struct ndis_nt_file file[NDIS_NT_OBJECTS]; /* installer-owned immutable names */
    struct { uint32_t value,share;unsigned file;bool live; } handle[NDIS_NT_OBJECTS];
    struct ndis_nt_irp irp[NDIS_NT_OBJECTS];
    uint32_t next_handle;
};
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
