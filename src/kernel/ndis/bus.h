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
 * Round 26 (lead decision 2): after the IDs, PiInitializeDevNode's
 * IRP_MN_QUERY_DEVICE_TEXT (DeviceTextDescription, then
 * DeviceTextLocationInformation, with the system locale),
 * IRP_MN_QUERY_BUS_INFORMATION, IRP_MN_QUERY_RESOURCES (the boot
 * configuration) and IRP_MN_QUERY_RESOURCE_REQUIREMENTS; every returned
 * block is copied and freed as the PnP manager frees it. Starting a child
 * (ndis_bus_child_start) is IopAssignDeviceResources then PiIrpStartDevice:
 * IRP_MN_FILTER_RESOURCE_REQUIREMENTS to the child's stack (NDIS, the
 * function driver, forwards it unchanged to the PDO: ReactOS
 * drivers/network/ndis/ndis/miniport.c NdisIDispatchPnp), the assignment
 * (pnp_resources.h), then IRP_MN_START_DEVICE with the raw and translated
 * lists, which NDIS forwards down before it initializes the miniport
 * (NdisIForwardIrpAndWait, NdisIPnPStartDevice). A conflict or a failed
 * START is a device problem (CM_PROB_NORMAL_CONFLICT, CM_PROB_FAILED_START),
 * not a fault.
 * Round 28 (lead decision 3): a child whose post-start state gives it a
 * problem (FAILED, DISABLED, REMOVED: PiUpdateDeviceState's
 * DeviceNodeAwaitingQueuedRemoval) is removed at once, as
 * PiDevNodeStateMachine's IopRemoveDevice does (ReactOS 0.4.15
 * devaction.c IopPrepareDeviceForRemoval, IopSendRemoveDevice): no IRP
 * when it is NOT_DISABLEABLE; IRP_MN_QUERY_REMOVE_DEVICE to its stack;
 * IRP_MN_QUERY_DEVICE_RELATIONS(RemovalRelations) and QUERY_REMOVE to
 * each; a veto sends IRP_MN_CANCEL_REMOVE_DEVICE to every device queried
 * (Microsoft "IRP_MN_QUERY_REMOVE_DEVICE": the relations and the device's
 * own stack); otherwise IRP_MN_REMOVE_DEVICE to the relations, then to the
 * child, its devnode reference dropped. NDIS, the child's function driver,
 * forwards the three IRPs down (CANCEL_REMOVE with NdisIForwardIrpAndWait)
 * and leaves the stack on REMOVE.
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
#include "pnp_resources.h"
#define NDIS_BUS_ID_BYTES 256u
#define NDIS_BUS_TEXT 128u          /* UTF-16 units kept of a device text, NUL included */
#define NDIS_BUS_LOCALE 0x0409u     /* LCID when the caller names none */
#define NDIS_BUS_CALL_US 2000000u
#define NDIS_BUS_NO_MATCH 0xffffffffu
#define NDIS_BUS_NO_CHILD 0xffffffffu
/* PNP_DEVICE_STATE bits (Microsoft "IRP_MN_QUERY_PNP_DEVICE_STATE"). */
#define NDIS_PNP_DEVICE_DISABLED 0x01u
#define NDIS_PNP_DEVICE_DONT_DISPLAY_IN_UI 0x02u
#define NDIS_PNP_DEVICE_FAILED 0x04u
#define NDIS_PNP_DEVICE_REMOVED 0x08u
#define NDIS_PNP_DEVICE_RESOURCE_REQUIREMENTS_CHANGED 0x10u
#define NDIS_PNP_DEVICE_NOT_DISABLEABLE 0x20u
struct ndis_bus_ops {
    void *context;
    /* Queue routine(args[0..argc)) in the host at PASSIVE_LEVEL; 1 with its token. */
    int (*call)(void *,uint32_t routine,unsigned argc,const uint32_t *args,uint32_t *token);
    /* 1 with the routine's returned value once the call returned. */
    int (*result)(void *,uint32_t token,uint32_t *status);
    bool (*live)(void *);
    /* Stop the host as a fault (hang, contained driver error). */
    void (*stop)(void *,const char *why,uint32_t routine);
    /* fx-ndis round 30 (lead decision 5): kernel memory for the child table
     * and the relation lists (zeroed), sized by what the bus driver
     * reports; no fixed number of children per bus. */
    void *(*alloc)(void *,unsigned bytes);
    void (*free)(void *,void *,unsigned bytes);
};
struct ndis_bus_child {
    uint32_t pdo;
    /* ASCII as ndis_nt_pnp_id returns them (multi-sz double-NUL-terminated). */
    char device_id[NDIS_BUS_ID_BYTES],instance_id[NDIS_BUS_ID_BYTES];
    char hardware_ids[NDIS_BUS_ID_BYTES],compatible_ids[NDIS_BUS_ID_BYTES];
    bool device_ok,instance_ok,hardware_ok,compatible_ok,capabilities_ok;
    uint32_t capabilities;                     /* DEVICE_CAPABILITIES flags word */
    bool removed;
    /* Round 26: DeviceDesc and LocationInformation (UTF-16, NUL-terminated;
     * empty when the driver returned none), PNP_BUS_INFORMATION's
     * LegacyBusType and BusNumber, the boot configuration and the
     * requirements (copies; 0 bytes when none), and the assignment: the
     * raw and translated lists START carried (host pool, kept until the
     * child's removal), its size, and the device problem (0 when started). */
    uint16_t description[NDIS_BUS_TEXT],location[NDIS_BUS_TEXT];
    bool bus_info_ok,started;
    uint32_t legacy_bus,bus_number;
    uint8_t boot[NDIS_PNP_LIST_BYTES],requirements[NDIS_PNP_LIST_BYTES];
    uint32_t boot_bytes,requirements_bytes;
    uint32_t raw,translated,resource_bytes,problem,failure_status;
    const char *problem_reason;
    /* Round 27: PiStartDeviceFinal's pass after START: the capabilities
     * again, IRP_MN_QUERY_PNP_DEVICE_STATE (device_state, state_ok), and
     * the started device's BusRelations (grandchildren: their count; a
     * network child has none, and CiukiOS does not enumerate deeper). */
    uint32_t device_state,grandchildren;
    bool state_ok;
    /* Round 27: PNP_BUS_INFORMATION's BusTypeGuid and the capabilities'
     * Address (address_ok unless MAXULONG), for IoGetDeviceProperty. */
    uint8_t bus_guid[16];
    uint32_t address;
    bool address_ok;
    /* Round 28 (lead decision 3): the queued removal after a post-start
     * problem. stack_removed: IRP_MN_REMOVE_DEVICE reached the child's stack
     * and the devnode's reference was dropped (DeviceNodeRemoved: no
     * further IRPs, the problem kept for Device Manager); removal_vetoed:
     * the removal was refused (NOT_DISABLEABLE, or a QUERY_REMOVE failed
     * and CANCEL_REMOVE was sent): the stack stays with its problem. */
    bool stack_removed,removal_vetoed;
    unsigned removal_relations;               /* RemovalRelations the child reported */
    /* Round 29 (lead decision 3): no translated boot configuration is kept;
     * DevicePropertyBootConfigurationTranslated answers STATUS_NOT_SUPPORTED
     * as Windows XP does (nt_services.c child_property). */
    /* Round 28: re-enumeration. gone: the bus no longer reports the child
     * (DNF_DEVICE_GONE); its removal is a surprise removal
     * (IRP_MN_SURPRISE_REMOVAL, then IRP_MN_REMOVE_DEVICE, no
     * QUERY_REMOVE), at once, or at the bus's removal for the child NDIS is
     * bound to (NDIS leaves it first). */
    bool gone;
    bool reported;                            /* round 30: in the re-enumeration's BusRelations */
};
enum ndis_bus_phase {
    NDIS_BUS_IDLE,NDIS_BUS_ENTRY,NDIS_BUS_ADD,NDIS_BUS_START,NDIS_BUS_RELATIONS,NDIS_BUS_CHILD,
    NDIS_BUS_ENUMERATED,NDIS_BUS_QUERY_REMOVE,NDIS_BUS_CANCEL_REMOVE,NDIS_BUS_REMOVE,NDIS_BUS_REMOVED,
    NDIS_BUS_VETOED,NDIS_BUS_FAILED,NDIS_BUS_CHILD_FILTER,NDIS_BUS_CHILD_START,
    NDIS_BUS_POST,NDIS_BUS_CHILD_POST,NDIS_BUS_CHILD_REMOVAL,NDIS_BUS_REENUMERATE,NDIS_BUS_GONE
};
struct ndis_bus {
    struct ndis_nt_services *services;
    struct ndis_bus_ops ops;
    uint32_t driver,registry_path,pdo,resources_raw,resources_translated,capabilities_block;
    /* Round 30 (lead decision 5): grown as the bus reports devices
     * (capacity entries; ops.alloc), released by ndis_bus_release. */
    struct ndis_bus_child *child;
    unsigned children,capacity;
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
    /* Round 26: the LCID of device-text queries (0: NDIS_BUS_LOCALE); the
     * child being started, the PCI function it is assigned from, and the
     * pool copy of the requirements FILTER carried. */
    uint32_t locale;
    unsigned starting;
    struct ndis_pnp_function function;
    uint32_t filter_list;
    /* Round 27: the bus device's own post-start answers (PiStartDeviceFinal
     * on the PCI function's devnode before its BusRelations) and the
     * problem a failed bring-up gives it (CM_PROB_*; 0 for FAILED_START). */
    uint32_t capabilities,device_state,problem;
    bool capabilities_ok,state_ok;
    /* Round 28: the queued removal's RemovalRelations (referenced device
     * objects), their count, the one being sent an IRP, how many were
     * queried before a veto. */
    uint32_t *removal;
    unsigned removals,removal_at,removal_queried,removal_capacity;
    /* Round 28: a re-enumeration's child kept from IRPs (the one NDIS is
     * bound to; NDIS_BUS_NO_CHILD none) and its first new child. */
    unsigned keep,first_new;
};
/* Begin the bring-up: driver is the bus driver's DRIVER_OBJECT
 * (ndis_nt_driver_create), path its RegistryPath UNICODE_STRING, pdo the PCI
 * PDO, raw/translated its CM_RESOURCE_LISTs (pool; 0 for none). 0 when
 * arguments are invalid. */
int ndis_bus_start(struct ndis_bus *,struct ndis_nt_services *,const struct ndis_bus_ops *,
                   uint32_t driver,uint32_t path,uint32_t pdo,uint32_t raw,uint32_t translated);
/* Round 26: assign and start enumerated child `index` from the PCI
 * function's resources: FILTER, the assignment, START. ndis_bus_poll then
 * returns 0 back in NDIS_BUS_ENUMERATED, with child.started, or with
 * child.problem (a conflict, a failed START: not a fault). 0 when the bus
 * is not enumerated, the index is invalid or the child started already. */
int ndis_bus_child_start(struct ndis_bus *,unsigned index,const struct ndis_pnp_function *);
/* Begin the orderly removal of an enumerated (or failed-to-start) bus. */
int ndis_bus_remove(struct ndis_bus *);
/* Round 30: the child table and relation list go back to ops.free. A new
 * start on the same record keeps them (cleared), so a child's record keeps
 * its address unless the bus reports more children than ever before. */
void ndis_bus_release(struct ndis_bus *);
/* fx-ndis round 28: the PnP manager's re-enumeration after an
 * IoInvalidateDeviceRelations(BusRelations) (ReactOS 0.4.15 devaction.c
 * PiEnumerateDevice): IRP_MN_QUERY_DEVICE_RELATIONS(BusRelations) to the
 * bus device; a known PDO's extra reference is released; a new PDO becomes
 * a child and gets PiInitializeDevNode's queries (child_step); a child no
 * longer reported is gone: a surprise removal (SURPRISE_REMOVAL, REMOVE,
 * its reference dropped), except child `keep` (NDIS bound: removed with the
 * bus) and a child whose stack is already removed (no IRP). A failed query
 * is no change. 0 when the bus is not enumerated or a call is outstanding;
 * ndis_bus_poll then returns 0 back in NDIS_BUS_ENUMERATED. */
int ndis_bus_reenumerate(struct ndis_bus *,unsigned keep);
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
/* fx-ndis round 26 (lead decision 3): one isolated host holding a WDM bus
 * package's driver (nvnetbus.sys) and the NDIS package installed on its
 * child device (nvefd.sys), sequenced as the Windows PnP manager does:
 *   begin: the PCI PDO, the bus driver's DRIVER_OBJECT (IopInitialize
 *     DriverModule) with RegistryPath \Registry\Machine\System\
 *     CurrentControlSet\Services\<service>, the PCI function's raw and
 *     translated lists (pnp_resources.h), then the bus bring-up;
 *   poll: enumeration, then the child whose IDs best score against the
 *     child package's matching ID (the INF hardware ID Setup selected:
 *     Windows binds the installed driver to that devnode), assigned and
 *     started (ndis_bus_child_start), its lists given to NDIS
 *     (ndis_services_child_resources) and the miniport bound to it
 *     (ndis_nt_pnp_child_bind): 0 then, and the caller starts the
 *     miniport (DriverEntry, MiniportInitialize). -ENODEV is a device
 *     problem (the bus driver refused, no child matches, a conflict, a
 *     failed START) with reason and problem; -EIO a fault (host stopped).
 *   remove/remove_poll: after the miniport's halt and unload, the miniport
 *     leaves the child's stack, the bus is removed (children first, a veto
 *     ends it: -EBUSY), then the bus driver's DriverUnload (DRIVER_OBJECT
 *     +0x34) when it has one, as the I/O manager unloads a PnP driver whose
 *     devices are gone (ReactOS 0.4.15 io/iomgr/driver.c IopUnloadDriver);
 *     none: it stays loaded. Each routine is bounded (NDIS_BUS_CALL_US). */
enum ndis_bus_host_state {
    NDIS_BUS_HOST_IDLE,NDIS_BUS_HOST_ENUMERATING,NDIS_BUS_HOST_STARTING,NDIS_BUS_HOST_READY,NDIS_BUS_HOST_PROBLEM,
    NDIS_BUS_HOST_REMOVING,NDIS_BUS_HOST_UNLOADING,NDIS_BUS_HOST_REMOVED,NDIS_BUS_HOST_FAILED,
    NDIS_BUS_HOST_ENUMERATED,NDIS_BUS_HOST_ATTACHED,NDIS_BUS_HOST_CHILD_PROBLEM
};
struct ndis_bus_host {
    struct ndis_bus bus;
    struct ndis_services *ndis;
    uint32_t pdo,driver,path,raw,translated;
    unsigned child;                 /* round 27: NDIS_BUS_NO_CHILD when no child is bound */
    enum ndis_bus_host_state state;
    uint32_t problem;
    const char *reason;
    uint32_t unload_token;uint64_t unload_due;bool unloading;
    /* Round 27 (lead decision 3): the bound child's problem while the bus
     * keeps running (NDIS_BUS_HOST_CHILD_PROBLEM), or why no child is bound
     * (child NDIS_BUS_NO_CHILD: no driver installed, no child matches). */
    uint32_t child_problem;
    const char *child_reason;
    /* Round 28: a re-enumeration in progress; the bound child vanished. */
    bool reenumerating,child_gone;
};
struct ndis_services;
int ndis_bus_host_begin(struct ndis_bus_host *,struct ndis_nt_services *,struct ndis_services *,const struct ndis_bus_ops *,
                        uint32_t image_start,uint32_t image_size,uint32_t entry,const char *service,
                        const uint8_t *partial,uint32_t partial_bytes,uint32_t bus_number);
/* Round 27 (lead decisions 3 and 4), in Windows' order:
 *   poll: the bus's bring-up and enumeration, then the child the package's
 *     matching ID selects (best identifier score; none when matching_id is
 *     NULL or empty, as with no child package installed, or when nothing
 *     matches): 0 in NDIS_BUS_HOST_ENUMERATED (h->child set, or
 *     NDIS_BUS_NO_CHILD with child_reason); -ENODEV when the bus itself has
 *     a problem (NDIS_BUS_HOST_PROBLEM); -EIO a fault; -EAGAIN.
 *   The caller then runs the miniport's DriverEntry, then attach (NDIS's
 *     AddDevice on the child PDO), then child_start; poll returns 0 in
 *     NDIS_BUS_HOST_READY (START and the post-start pass done, the lists
 *     given to NDIS: MiniportInitialize may run), or -ENODEV in
 *     NDIS_BUS_HOST_CHILD_PROBLEM with child_problem/child_reason: the
 *     child's problem, NDIS detached, the bus still running.
 *   child_failed: the miniport's DriverEntry or MiniportInitialize failed
 *     (a CM_PROB_* code): NDIS detaches, the bus keeps running. */
int ndis_bus_host_poll(struct ndis_bus_host *,uint64_t now,const char *matching_id);
int ndis_bus_host_attach(struct ndis_bus_host *);
int ndis_bus_host_child_start(struct ndis_bus_host *);
int ndis_bus_host_child_failed(struct ndis_bus_host *,uint32_t problem,const char *why);
int ndis_bus_host_remove(struct ndis_bus_host *);
/* Round 28: while the bus runs (READY, a bus without a bound child, or a
 * child with a problem), a pending IoInvalidateDeviceRelations(BusRelations)
 * (services->relations bit 0) re-enumerates it: -EAGAIN while it runs, 0
 * idle or done (child_gone set when the bound child vanished), -EIO a fault. */
int ndis_bus_host_service(struct ndis_bus_host *,uint64_t now);
/* -EAGAIN, 0 removed (and unloaded when it could be), -EBUSY vetoed,
 * -EIO a fault. */
int ndis_bus_host_remove_poll(struct ndis_bus_host *,uint64_t now);
#endif
