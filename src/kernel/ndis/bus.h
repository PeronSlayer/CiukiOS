/* fx-ndis round 25: the bus-driver host's PnP manager model.
 *
 * A WDM bus driver (nvnetbus.sys) runs in the isolated NDIS host of its PCI
 * function and enumerates the child device the NDIS miniport (nvefd) binds
 * to. The sequence follows the Windows NT PnP manager as ReactOS 0.4.15
 * implements it:
 *   - io/iomgr/driver.c IopInitializeDriverModule: DriverEntry(DriverObject,
 *     RegistryPath); a failure status is STATUS_FAILED_DRIVER_ENTRY;
 *   - io/pnpmgr/devaction.c PiCallDriverAddDevice: DriverExtension->
 *     AddDevice(DriverObject, PhysicalDeviceObject) on the PCI PDO;
 *   - pnpirp.c PiIrpStartDevice: IRP_MN_START_DEVICE with the raw and
 *     translated CM_RESOURCE_LISTs;
 *   - PiIrpQueryDeviceRelations(BusRelations) and PiEnumerateDevice: the
 *     children get DO_BUS_ENUMERATED_DEVICE; a failed query is no children;
 *   - PiInitializeDevNode for each child: BusQueryDeviceID, then
 *     IRP_MN_QUERY_CAPABILITIES, BusQueryInstanceID (IopCreateDeviceInstance
 *     Path), BusQueryHardwareIDs, BusQueryCompatibleIDs (IopQueryHardware
 *     Ids/IopQueryCompatibleIds); IDs validated as IopValidateID;
 *   - removal (Microsoft "IRP_MN_REMOVE_DEVICE": an orderly removal sends
 *     IRP_MN_QUERY_REMOVE_DEVICE first): QUERY_REMOVE to the children, then
 *     to the bus device; a veto sends IRP_MN_CANCEL_REMOVE_DEVICE to every
 *     device already queried and ends the removal; otherwise REMOVE_DEVICE to
 *     the children (their devnode reference dropped), then to the bus device.
 * Every IRP is IopSynchronousCall's (nt_services.h ndis_nt_pnp_begin/end).
 * Each driver routine runs in the host at PASSIVE_LEVEL; a routine that does
 * not return, or an IRP it pends and never completes, within
 * NDIS_BUS_CALL_US is a hang: the host is stopped as a fault (its attempt
 * record), as every other host call. */
#ifndef CIUKI_NDIS_BUS_H
#define CIUKI_NDIS_BUS_H
#include <stdbool.h>
#include <stdint.h>
#include "nt_services.h"
#define NDIS_BUS_CHILDREN 4u
#define NDIS_BUS_ID_BYTES 256u
#define NDIS_BUS_CALL_US 2000000u
#define NDIS_BUS_NO_MATCH 0xffffffffu
struct ndis_bus_ops {
    void *context;
    /* Queue routine(args[0..argc)) in the host at PASSIVE_LEVEL; 1 with its token. */
    int (*call)(void *,uint32_t routine,unsigned argc,const uint32_t *args,uint32_t *token);
    /* 1 with the routine's returned value once the call returned. */
    int (*result)(void *,uint32_t token,uint32_t *status);
    bool (*live)(void *);
    /* Stop the host as a fault (hang, contained driver error). */
    void (*stop)(void *,const char *why,uint32_t routine);
};
struct ndis_bus_child {
    uint32_t pdo;
    /* ASCII as ndis_nt_pnp_id returns them (multi-sz double-NUL-terminated). */
    char device_id[NDIS_BUS_ID_BYTES],instance_id[NDIS_BUS_ID_BYTES];
    char hardware_ids[NDIS_BUS_ID_BYTES],compatible_ids[NDIS_BUS_ID_BYTES];
    bool device_ok,instance_ok,hardware_ok,compatible_ok,capabilities_ok;
    uint32_t capabilities;                     /* DEVICE_CAPABILITIES flags word */
    bool removed;
};
enum ndis_bus_phase {
    NDIS_BUS_IDLE,NDIS_BUS_ENTRY,NDIS_BUS_ADD,NDIS_BUS_START,NDIS_BUS_RELATIONS,NDIS_BUS_CHILD,
    NDIS_BUS_ENUMERATED,NDIS_BUS_QUERY_REMOVE,NDIS_BUS_CANCEL_REMOVE,NDIS_BUS_REMOVE,NDIS_BUS_REMOVED,
    NDIS_BUS_VETOED,NDIS_BUS_FAILED
};
struct ndis_bus {
    struct ndis_nt_services *services;
    struct ndis_bus_ops ops;
    uint32_t driver,registry_path,pdo,resources_raw,resources_translated,capabilities_block;
    struct ndis_bus_child child[NDIS_BUS_CHILDREN];
    unsigned children;
    enum ndis_bus_phase phase;
    /* Progress: the device (child index, children for the bus device) and the
     * step within it; a routine call in flight (token, routine, deadline);
     * an IRP whose routine returned STATUS_PENDING (irp_wait). */
    unsigned at,step,queried;
    uint32_t token,routine;uint64_t due;
    bool calling,irp_wait,irp_kernel;
    /* NTSTATUS of the step that failed the bring-up (DriverEntry, AddDevice,
     * START), the vetoing QUERY_REMOVE's, and the reason text. */
    uint32_t failure;
    const char *reason;
};
/* Begin the bring-up: driver is the bus driver's DRIVER_OBJECT
 * (ndis_nt_driver_create), path its RegistryPath UNICODE_STRING, pdo the PCI
 * PDO, raw/translated its CM_RESOURCE_LISTs (pool; 0 for none). 0 when
 * arguments are invalid. */
int ndis_bus_start(struct ndis_bus *,struct ndis_nt_services *,const struct ndis_bus_ops *,
                   uint32_t driver,uint32_t path,uint32_t pdo,uint32_t raw,uint32_t translated);
/* Begin the orderly removal of an enumerated (or failed-to-start) bus. */
int ndis_bus_remove(struct ndis_bus *);
/* Advance: -EAGAIN while a routine or IRP is outstanding; 0 when the
 * current sequence ended (NDIS_BUS_ENUMERATED, NDIS_BUS_REMOVED or
 * NDIS_BUS_VETOED); -ENODEV when the driver refused (DriverEntry, AddDevice
 * or START failed: phase NDIS_BUS_FAILED, the host still live for an orderly
 * stop); -EIO when the host is not live or was stopped as a fault. */
int ndis_bus_poll(struct ndis_bus *,uint64_t now);
/* Microsoft's identifier score (Identifier Score, Windows Vista and later;
 * the same order Windows 2000/XP Setup uses) of an INF Models entry
 * (model[0] its hardware ID, model[1..count) its compatible IDs) against a
 * device's hardware and compatible ID lists (multi-sz): 0x0HHH device
 * hardware ID = INF hardware ID, 0x1HHH device hardware ID = INF compatible
 * ID, 0x2HHH device compatible ID = INF hardware ID, 0x3HHH (j + k*0x100)
 * device compatible ID = INF compatible ID; lower is better; IDs compare
 * case-insensitively; NDIS_BUS_NO_MATCH when nothing matches. */
uint32_t ndis_bus_id_score(const char *hardware,const char *compatible,const char *const *model,unsigned count);
#endif
