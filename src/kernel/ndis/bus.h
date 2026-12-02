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
 * Round 32 (the devnode tree): a devnode below the function may itself be
 * a bus. A WDM bus package installed on it (ndis_bus_add_driver: its
 * matching ID, its image already loaded in the host) is its function
 * driver, as PiDevNodeStateMachine (ReactOS 0.4.15 devaction.c) runs it:
 * the tree is walked depth first, a devnode before its children, each as
 * far as it goes: DriverEntry once per driver (PiCallDriverAddDevice;
 * CM_PROB_FAILED_DRIVER_ENTRY on failure), AddDevice on the devnode's PDO
 * (CM_PROB_FAILED_ADD and the stack's queued removal on failure), the
 * resource assignment and START (a failed START removes the stack: Microsoft
 * "Understanding When Remove IRPs Are Issued", 8), PiStartDeviceFinal, then
 * its BusRelations (PiEnumerateDevice): every PDO without a devnode becomes
 * its last child, a PDO that already has one gets no second (ReactOS),
 * an FDO or filter reported as a child is a contained fault (Windows'
 * PNP_DETECTED_FATAL_ERROR 0xCA, 2). The new devnodes get PiInitializeDevNode's
 * queries, then the walk goes on into them. No depth or width bound but
 * memory and the host's device table (nt_services.h NDIS_NT_DEVICES): a
 * devnode is made only for a fresh PDO, so a driver reporting itself or an
 * ancestor cannot make a cycle. A devnode's problem stops only its own
 * subtree; its parents keep running. Removal walks the tree bottom-up (a
 * devnode after its descendants, the function's bus device last); a
 * re-enumeration queries every started bus of the tree (the function's
 * first), surprise-removes a vanished devnode with everything below it,
 * bottom-up, and walks the tree again for new bus devnodes. The network
 * child may be any devnode of the tree (ndis_bus_host_poll). A child bus's
 * driver stays loaded until the bus is removed: its image cannot be loaded
 * afresh inside a running host, and Microsoft's PnP contract lets the Unload
 * routine run at any time after all the driver's devices are removed
 * ("PnP Driver's Unload Routine"); the host's unload calls it then.
 * Round 33 (decision 3c): a child bus's driver whose package is replaced or
 * removed leaves its devnodes in place, the rest of the tree running
 * (ndis_bus_host_driver_remove); the host's held-image release then calls
 * its DriverUnload and unloads its image (native.h
 * ndis_native_driver_release), and a new driver loaded into the running host
 * takes the devnodes through a walk.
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
    /* NDIS's upper-edge PnP pass before the lower QUERY/CANCEL_REMOVE.
     * 1 with NT status, -EAGAIN while a protocol owes completion. */
    int (*net_pnp)(void *,uint32_t device,bool cancel,uint32_t *status);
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
    /* fx-ndis round 33 (agent B): a child bus's devnode whose stack a queued
     * removal took (a failed AddDevice or START, codes 31/10) keeps its
     * devnode's PDO reference, so a new driver for it (its bus package
     * replaced) is tried on it as Windows tries it; the reference goes when
     * the devnode does (a removal, DNF_DEVICE_GONE). */
    bool pdo_held;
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
    /* fx-ndis round 32: the devnode tree (bus.h "Round 32"). parent: 0 when
     * the function's own bus driver reported the devnode, else 1 + the index
     * of the devnode whose function driver reported it (always a lower
     * index: a devnode is made after its parent); depth: 1 below the
     * function's bus driver. driver: 0, or 1 + the index in drivers[] of
     * the bus package's driver that is this devnode's function driver (a
     * child bus); added: its AddDevice attached an FDO; enumerated: its
     * BusRelations made devnodes (grandchildren counts them). */
    unsigned parent,depth,driver;
    bool added,enumerated;
};
/* fx-ndis round 32: a WDM bus package installed on a devnode below the
 * function (its matching ID one of the devnode's IDs, the MatchingDeviceId
 * Setup recorded), its image loaded in the host with the other modules.
 * The PnP manager loads it for the first devnode it matches (DriverEntry
 * once: object and path are made then), calls its AddDevice on each such
 * devnode, and unloads it (DriverUnload) when the bus is removed. state:
 * NDIS_BUS_DRIVER_*; failure: the failing DriverEntry's NTSTATUS; devices:
 * devnodes whose stack it joined. */
#define NDIS_BUS_DRIVER_LOADED 0u
#define NDIS_BUS_DRIVER_ENTERED 1u
#define NDIS_BUS_DRIVER_FAILED 2u
#define NDIS_BUS_DRIVER_UNLOADED 3u
/* fx-ndis round 33 (decision 3c): the driver left its devnodes in place
 * (ndis_bus_host_driver_remove); its DriverUnload and image are the host's
 * held-image release (native.h), never bus.c's, and no devnode matches it. */
#define NDIS_BUS_DRIVER_RETIRED 4u
/* CM_PROB_NEED_RESTART (Microsoft "Device Manager Error Messages", code 14:
 * "This device cannot work properly until you restart your computer"). */
#ifndef NDIS_PNP_PROBLEM_NEED_RESTART
#define NDIS_PNP_PROBLEM_NEED_RESTART 14u
#endif
struct ndis_bus_driver {
    char matching_id[NDIS_BUS_ID_BYTES];
    char service[64];
    char name[128];                           /* the package's INF name (ANSI), for Device Manager */
    uint32_t image_start,image_size,entry;
    uint32_t object,path,failure;
    uint8_t state;
    unsigned devices;
    /* fx-ndis round 33 (decision 3b): the package's INF DriverVer (Microsoft
     * "INF DriverVer Directive"): date as yyyymmdd (0 when absent or
     * invalid: older than any dated package), version w.x.y.z as one 64-bit
     * number (0 when absent); ndis_bus_driver_dated. retiring: its devnodes
     * are being removed in place (no devnode matches it any more). */
    uint32_t date;
    uint64_t version;
    bool retiring;
    bool net_precedes; /* full tie: network INF enumerated before this bus INF */
};
/* fx-ndis round 33 (decision 3a): one device of an orderly removal, in the
 * order its IRP_MN_QUERY_REMOVE_DEVICE went: a devnode (or the function's
 * bus device), or a removal relation the device at position owner of the
 * removal order reported (bus.h ndis_bus_remove); its reference is the
 * PnP manager's until REMOVE or CANCEL. */
struct ndis_bus_target { uint32_t object;unsigned owner;bool relation,queried,removed; };
enum ndis_bus_phase {
    NDIS_BUS_IDLE,NDIS_BUS_ENTRY,NDIS_BUS_ADD,NDIS_BUS_START,NDIS_BUS_RELATIONS,NDIS_BUS_CHILD,
    NDIS_BUS_ENUMERATED,NDIS_BUS_QUERY_REMOVE,NDIS_BUS_CANCEL_REMOVE,NDIS_BUS_REMOVE,NDIS_BUS_REMOVED,
    NDIS_BUS_VETOED,NDIS_BUS_FAILED,NDIS_BUS_CHILD_FILTER,NDIS_BUS_CHILD_START,
    NDIS_BUS_POST,NDIS_BUS_CHILD_POST,NDIS_BUS_CHILD_REMOVAL,NDIS_BUS_REENUMERATE,NDIS_BUS_GONE,
    NDIS_BUS_SUBTREE                          /* round 32: the devnode tree walk (child buses) */
};
struct ndis_bus {
    bool net_notified;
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
    /* fx-ndis round 32: the child buses' drivers (ndis_bus_add_driver;
     * ops.alloc, kept across starts like the child table); the removal
     * order (descendants before their parent, the bus device last:
     * NDIS_BUS_NO_CHILD); the tree walk (the devnode, its step, whether
     * one runs); the phase a child's start or queued removal returns to;
     * the NDIS child package's matching ID (a devnode it matches at least
     * as well as a bus package's is left to NDIS); the bus devnode a
     * re-enumeration queries (0 the function's, else 1 + its index); the
     * PDOs a bus reported that already had a devnode (ignored, as
     * ReactOS's PiEnumerateDevice ignores them). */
    struct ndis_bus_driver *drivers;
    unsigned driver_count,driver_capacity;
    unsigned *order;
    unsigned orders,order_capacity;
    unsigned walk,walk_step;
    bool walking;
    enum ndis_bus_phase resume;
    const char *exclude;
    unsigned renum,foreign;
    /* fx-ndis round 32 (agent H): the bus devices a re-enumeration queries
     * (the PDOs IoInvalidateDeviceRelations named, or a device stacked on
     * one); requery_all: every started bus (none was named, or more than
     * nt_services.h kept). */
    uint32_t requery[NDIS_NT_INVALIDATED];
    unsigned requeries;
    bool requery_all;
    /* fx-ndis round 33 (decision 3a): the orderly removal's devices in
     * query order (ops.alloc, grown as relations are reported; released at
     * the removal's end and by ndis_bus_release), the one being sent an
     * IRP, how many were queried. subtree: 1 + the devnode whose subtree an
     * in-place removal takes (0: the whole tree); its result subtree_result
     * (1 removed, -EBUSY vetoed, -EXDEV a removal relation outside the
     * subtree: a wider removal is needed); escalate: that last case. */
    struct ndis_bus_target *targets;
    unsigned target_count,target_capacity,target_at;
    unsigned subtree;
    int subtree_result;
    bool escalate;
    /* Round 33 (lead, decision 3c): the network child (1 + its index; 0
     * none) inside an in-place removal: before its IRP_MN_REMOVE_DEVICE the
     * removal waits (net_halt_wanted) until the host has halted the miniport
     * (ndis_bus_net_halted), as NDIS halts it on REMOVE; then NDIS leaves the
     * child's stack and the REMOVE goes on. net_removed: that happened. */
    unsigned net_child;
    bool net_halt_wanted,net_halted,net_removed;
    /* Round 33 (decision 3b): the network package's DriverVer (the INF
     * the child package was installed from; ndis_bus_net_dated). */
    uint32_t exclude_date;
    uint64_t exclude_version;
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
/* Begin the orderly removal of an enumerated (or failed-to-start) bus.
 * Round 32: every devnode of the tree, descendants before their parent
 * (Microsoft "Removing a Device in a Function Driver": the PnP manager
 * removes the children's function and filter drivers before it sends the
 * remove IRP to the parent bus device), the function's bus device last. 0
 * also when the order list cannot be allocated.
 * fx-ndis round 33 (decision 3a), the order as Microsoft documents it
 * ("Handling an IRP_MN_QUERY_REMOVE_DEVICE Request": the PnP manager sends
 * IRP_MN_QUERY_REMOVE_DEVICE to the drivers for the device's descendants
 * first, then to the device; "Handling an IRP_MN_REMOVE_DEVICE Request":
 * IRP_MN_REMOVE_DEVICE to the device's children before the device;
 * "IRP_MN_QUERY_DEVICE_RELATIONS": RemovalRelations are queried before a
 * device's drivers are removed and "the order in which removal relations
 * are removed is undefined"):
 *   QUERY: each device in the removal order (a devnode after its
 *     descendants, the function's bus device last), then its
 *     RemovalRelations (ReactOS 0.4.15 devaction.c IopPrepareDeviceForRemoval
 *     queries them after the device's own QUERY_REMOVE), then QUERY_REMOVE
 *     to each relation not already part of the removal (a devnode of the
 *     removal, or a relation another device reported, keeps one entry: its
 *     extra reference goes);
 *   a veto (a failed QUERY_REMOVE): IRP_MN_CANCEL_REMOVE_DEVICE to every
 *     device queried, the vetoing one included (Microsoft
 *     "IRP_MN_CANCEL_REMOVE_DEVICE": the device may not be remove-pending
 *     "because the driver failed the previous IRP_MN_QUERY_REMOVE_DEVICE"),
 *     in the reverse of the query order: a device before its removal
 *     relations' and its descendants' (Microsoft "Handling an
 *     IRP_MN_CANCEL_REMOVE_DEVICE Request": the device, its removal
 *     relations, its children; a cancel returns a device to its started
 *     state, and a bus device starts before its children: "Device Tree");
 *   REMOVE: in the removal order, each device's removal relations just
 *     before it (ReactOS IopSendRemoveDeviceRelations precedes the
 *     device's IopSendRemoveDevice), every relation's reference dropped.
 * A gone devnode (surprise) gets no QUERY_REMOVE, no CANCEL and no
 * relation query. */
int ndis_bus_remove(struct ndis_bus *);
/* fx-ndis round 33 (decision 3c): the orderly removal (same order) of
 * devnode k's subtree only, while the rest of the tree keeps running, as
 * the Windows PnP manager removes one device's stack to change its driver
 * (Microsoft "IRP_MN_QUERY_REMOVE_DEVICE": sent "if a user requests to
 * update driver(s) for the device"; "Understanding When Remove IRPs Are
 * Issued", 3: the device is then reinstated through AddDevice and
 * IRP_MN_START_DEVICE). k's devnode stays (its PDO is its parent's): its
 * stack is gone, it has no driver, no resources, no problem, and a walk
 * gives it the best driver registered (ndis_bus_walk); its descendants'
 * devnodes go with their stacks. A device of the subtree reporting
 * NOT_DISABLEABLE refuses it without an IRP (ReactOS
 * IopPrepareDeviceForRemoval: "Removal not allowed"). ndis_bus_poll ends in
 * NDIS_BUS_ENUMERATED with subtree_result: 1 removed, -EBUSY vetoed (every
 * device queried got CANCEL_REMOVE), -EXDEV a removal relation outside the
 * subtree (cancelled likewise: the caller needs a wider removal). 0 when
 * the bus is busy or k is not a live devnode. */
int ndis_bus_devnode_remove(struct ndis_bus *,unsigned k);
/* Whether devnode k is root or lies below it. */
bool ndis_bus_in_subtree(const struct ndis_bus *,unsigned k,unsigned root);
/* fx-ndis round 33 (decision 3b): Windows' driver selection among the
 * packages that match one devnode (Microsoft "Overview of the Driver
 * Package Selection Process", "How Windows Selects Driver Packages"): the
 * lowest rank (the identifier score, ndis_bus_id_score; CiukiOS packages
 * carry no signature or feature score, so those parts are equal), then the
 * most recent DriverVer date, then the highest DriverVer version; "for
 * driver packages that have equal rank, date, and version, Windows can
 * select any driver package". ndis_bus_better: 1 when a wins, -1 when b
 * wins, 0 on a full tie. ndis_bus_driver_ver parses "mm/dd/yyyy[,w.x.y.z]"
 * (hyphens allowed in the date, blanks around the fields): 1 with the date
 * (yyyymmdd) and version, 0 when the date is invalid (both 0 then: an
 * undated package ranks after every dated one). ndis_bus_driver_dated
 * records it for registered driver index (0 when index is invalid);
 * ndis_bus_net_dated for the network package (the child package NDIS
 * binds). On a full tie the installed worker records INF enumeration
 * order in net_precedes, and SetupAPI keeps the earlier of equally ranked
 * and dated drivers (ReactOS 0.4.15 dll/win32/setupapi/driver.c
 * AddKnownDriverToList inserts a driver after its equals;
 * SetupDiSelectBestCompatDrv takes the first); among bus packages, the one
 * registered first. Never problem code 28 for both. */
static inline int ndis_bus_better(uint32_t rank_a,uint32_t date_a,uint64_t version_a,uint32_t rank_b,uint32_t date_b,uint64_t version_b)
{
    if(rank_a!=rank_b) return rank_a<rank_b?1:-1;                       /* the lowest rank */
    if(date_a!=date_b) return date_a>date_b?1:-1;                       /* the most recent date */
    if(version_a!=version_b) return version_a>version_b?1:-1;           /* the highest version */
    return 0;                                                           /* "Windows can select any" */
}
static inline const char *ndis_bus_blanks(const char *s) { while(s && (*s==' ' || *s=='\t')) s++;return s; }
/* A decimal field of at most digits digits, at most limit; 0 when absent. */
static inline int ndis_bus_field(const char **s,unsigned digits,uint32_t limit,uint32_t *out)
{
    uint32_t v=0;unsigned n=0;const char *p=*s;
    while(*p>='0' && *p<='9') { if(++n>digits) return 0;v=v*10u+(uint32_t)(*p-'0');p++; }
    if(!n || v>limit) return 0;
    *out=v;*s=p;return 1;
}
static inline int ndis_bus_driver_ver(const char *text,uint32_t *date,uint64_t *version)
{
    if(!date || !version) return 0;
    *date=0;*version=0;
    const char *s=ndis_bus_blanks(text);uint32_t month=0,day=0,year=0;
    if(!s || !ndis_bus_field(&s,2,12,&month) || !month || (*s!='/' && *s!='-')) return 0;
    const char separator=*s++;
    if(!ndis_bus_field(&s,2,31,&day) || !day || *s++!=separator || !ndis_bus_field(&s,4,9999,&year) || year<1980u) return 0;
    s=ndis_bus_blanks(s);
    uint64_t v=0;
    if(*s==',') {
        s=ndis_bus_blanks(s+1);
        /* w.x.y.z, each below 65535 (a part left out is 0). */
        for(unsigned part=0;part<4;part++) {
            uint32_t x=0;
            if(*s>='0' && *s<='9') { if(!ndis_bus_field(&s,5,65534,&x)) { v=0;break; } }
            v=(v<<16)|x;
            if(part<3) { if(*s=='.') s++;else { v<<=16u*(3u-part);break; } }
        }
    }
    *date=year*10000u+month*100u+day;*version=v;return 1;
}
int ndis_bus_driver_dated(struct ndis_bus *,unsigned index,const char *driver_ver);
void ndis_bus_net_dated(struct ndis_bus *,const char *driver_ver);
/* fx-ndis round 32: register a bus package's driver for devnodes below the
 * function (struct ndis_bus_driver); index, or -1 (invalid, no memory). */
int ndis_bus_add_driver(struct ndis_bus *,const char *matching_id,uint32_t image_start,uint32_t image_size,uint32_t entry,
                        const char *service,const char *name);
/* fx-ndis round 32: the devnode tree in the PnP manager's order (depth
 * first, a devnode before its children, children in the order their bus
 * reported them: ReactOS 0.4.15 devaction.c PiDevNodeStateMachine).
 * ndis_bus_parent: the parent's index (NDIS_BUS_NO_CHILD: the function's
 * bus driver). ndis_bus_preorder_next: the devnode after k
 * (NDIS_BUS_NO_CHILD: the first), NDIS_BUS_NO_CHILD after the last. */
static inline unsigned ndis_bus_parent(const struct ndis_bus *b,unsigned k)
{ return k<b->children && b->child[k].parent && b->child[k].parent-1u<k?b->child[k].parent-1u:NDIS_BUS_NO_CHILD; }
static inline unsigned ndis_bus_first_child(const struct ndis_bus *b,unsigned k)
{
    for(unsigned j=k==NDIS_BUS_NO_CHILD?0u:k+1u;j<b->children;j++) if(ndis_bus_parent(b,j)==k) return j;
    return NDIS_BUS_NO_CHILD;
}
static inline unsigned ndis_bus_next_sibling(const struct ndis_bus *b,unsigned k)
{
    const unsigned up=ndis_bus_parent(b,k);
    for(unsigned j=k+1u;j<b->children;j++) if(ndis_bus_parent(b,j)==up) return j;
    return NDIS_BUS_NO_CHILD;
}
static inline unsigned ndis_bus_preorder_next(const struct ndis_bus *b,unsigned k)
{
    unsigned f=ndis_bus_first_child(b,k);
    if(f!=NDIS_BUS_NO_CHILD || k==NDIS_BUS_NO_CHILD) return f;
    for(unsigned guard=0;k!=NDIS_BUS_NO_CHILD && guard<=b->children;guard++) {
        unsigned s=ndis_bus_next_sibling(b,k);
        if(s!=NDIS_BUS_NO_CHILD) return s;
        k=ndis_bus_parent(b,k);
    }
    return NDIS_BUS_NO_CHILD;
}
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
    /* Round 32: the child buses' drivers still to unload (counting down
     * drivers[]), and whether the DriverUnload in flight is one of theirs. */
    unsigned unload_at;
    bool unload_child;
    /* fx-ndis round 33 (decision 3c): 1 + the child-bus driver whose
     * devnodes are being removed in place (ndis_bus_host_driver_remove),
     * and the result once it ended (replace_done): 1 every devnode it drove
     * was removed and the driver retired; -EBUSY a removal was vetoed (the
     * driver keeps the devnodes still on it, each marked
     * NDIS_PNP_PROBLEM_NEED_RESTART); -EXDEV a removal relation reached
     * outside the subtree: nothing is removed by this call past what
     * already went (the caller restarts the whole host instead). */
    unsigned replacing;
    int replace_result;
    bool replace_done;
    /* Round 33 (lead): the network child was removed with a devnode the
     * replacement took: NDIS waits for the new driver's devnodes
     * (ndis_bus_host_rebind). */
    bool rebind;
};
struct ndis_services;
/* fx-ndis round 32: the bus packages installed on devnodes below a PCI
 * function (package_kernel.c), each with its image's store path; the
 * caller releases each record (ndis_package_release). The host loads their
 * images with its modules and registers each (ndis_bus_add_driver: its
 * hardware ID is the devnode's matching ID). NDIS_BUS_CHILD_PACKAGES: the
 * host's module table (ntimage.h NDIS_HOST_MODULES, the function's bus
 * driver and the miniport beside them) bounds how many one host loads. */
#define NDIS_BUS_CHILD_PACKAGES 4u
struct ndp_manifest;
struct pci_func;
struct ndis_child_bus_package { struct ndp_manifest *package;char path[240]; };
unsigned ndis_package_child_buses(const struct pci_func *,struct ndis_child_bus_package *,unsigned cap);
int ndis_bus_host_begin(struct ndis_bus_host *,struct ndis_nt_services *,struct ndis_services *,const struct ndis_bus_ops *,
                        uint32_t image_start,uint32_t image_size,uint32_t entry,const char *service,
                        const uint8_t *partial,uint32_t partial_bytes,uint32_t bus_number);
/* Round 27 (lead decisions 3 and 4), in Windows' order:
 *   poll: the bus's bring-up and enumeration, then the child the package's
 *     matching ID selects (best identifier score; none when matching_id is
 *     NULL or empty, as with no child package installed, or when nothing
 *     matches; round 32: any devnode of the tree not driven by a bus
 *     package and without a problem, the first in the PnP manager's order
 *     on a tie; round 33 (decision 3b): a devnode the network package and a
 *     bus package both match goes to the one Windows' driver selection
 *     picks, ndis_bus_better: rank, then DriverVer date, then version, the
 *     first INF enumerated on a full tie; never code 28 for both): 0 in
 *     NDIS_BUS_HOST_ENUMERATED (h->child set, or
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
/* fx-ndis round 32 (agent H): a bus package registered after the
 * enumeration (ndis_bus_add_driver on a running bus) drives its devnodes:
 * the tree walk runs again from ENUMERATED (DriverEntry, AddDevice, START,
 * BusRelations of each devnode it matches; devnodes already driven, with a
 * problem or removed are skipped); ndis_bus_host_service polls it as a
 * re-enumeration. 1 started, 0 when the bus is busy or not running. */
int ndis_bus_walk(struct ndis_bus *);
int ndis_bus_host_walk(struct ndis_bus_host *);
int ndis_bus_host_remove(struct ndis_bus_host *);
/* fx-ndis round 33 (decision 3c): the child-bus driver d leaves every
 * devnode it drives, in place, while the bus and the other devnodes keep
 * running (the network child too; below one of those devnodes it is halted
 * and removed with it: ndis_bus_net_halted): for each devnode it
 * drives, ndis_bus_devnode_remove; then the driver is RETIRED (its
 * DriverUnload and image are the caller's held-image release). Polled by
 * ndis_bus_host_service; replace_done and replace_result report the end.
 * 1 started, 0 when the bus is busy, not running, or d is not a driver. A
 * new driver registered for those devnodes then drives them through
 * ndis_bus_host_walk. */
int ndis_bus_host_driver_remove(struct ndis_bus_host *,unsigned d);
/* fx-ndis round 33 (lead, decision 3c, "restart that device alone"): the
 * running network child below a devnode the replacement removes is not a
 * reason to restart the host any more. The removal queries it as any
 * devnode; before its REMOVE it stops with bus.net_halt_wanted until the
 * host has halted the miniport (MiniportHalt after its protocols unbound,
 * as NDIS does on IRP_MN_REMOVE_DEVICE: ReactOS 0.4.15 miniport.c
 * NdisIPnPRemoveDevice -> NdisIPnPStopDevice) and called
 * ndis_bus_net_halted; NDIS then leaves the child's stack and the REMOVE
 * goes on. At the end the host is NDIS_BUS_HOST_ENUMERATED without a child
 * (rebind set): once the new driver's walk ended, ndis_bus_host_rebind
 * selects the child again from the tree (ndis_bus_host_poll, as at the
 * host's start), then attach, child_start and MiniportInitialize on the
 * new child PDO, in the same host. 1 accepted, 0 when nothing waits. */
int ndis_bus_net_halted(struct ndis_bus *);
int ndis_bus_host_rebind(struct ndis_bus_host *);
/* Round 28: while the bus runs (READY, a bus without a bound child, or a
 * child with a problem), a pending IoInvalidateDeviceRelations(BusRelations)
 * (services->relations bit 0) re-enumerates it: -EAGAIN while it runs, 0
 * idle or done (child_gone set when the bound child vanished), -EIO a fault. */
int ndis_bus_host_service(struct ndis_bus_host *,uint64_t now);
/* -EAGAIN, 0 removed (and unloaded when it could be), -EBUSY vetoed,
 * -EIO a fault. */
int ndis_bus_host_remove_poll(struct ndis_bus_host *,uint64_t now);
#endif
