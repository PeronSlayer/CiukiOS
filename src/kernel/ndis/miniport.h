/* NT NDIS 3/4/5 i386 upper edge. All addresses below are process VAs, never C pointers.
 * Sources: docs/design/ndis-host-netif.md. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_MINIPORT_H
#define CIUKI_NDIS_MINIPORT_H
#include "nt_runtime.h"
#include "channel.h"
#include "binding.h"
#include "irda.h"
#define NDIS_SUCCESS 0u
#define NDIS_PENDING 0x103u
#define NDIS_FAILURE 0xc0000001u
#define NDIS_RESOURCES 0xc000009au
#define NDIS_NOT_SUPPORTED 0xc00000bbu
#define NDIS_INVALID_LENGTH 0xc0010014u
#define NDIS_BUS_MASTER 8u
#define NDIS_DESERIALIZE 0x20u
#define NDIS_PACKET_BYTES 192u
/* One NDIS 5.1 NDIS_PACKET_STACK (IMReserved[2], NdisReserved[4]) after
 * each host packet descriptor; NdisIMGetCurrentPacketStack returns it. */
#define NDIS_PACKET_STACK_BYTES 24u
#define NDIS_CONTROL_BYTES 1024u
/* fx-ndis round 30: a miniport's upper edge below protocols (upper.h).
 * Protocol sends in flight on one adapter, and the protocol-held receive
 * packets (NdisMIndicateReceivePacket with NDIS_STATUS_SUCCESS until the
 * last NdisReturnPackets): beyond them a send answers NDIS_STATUS_RESOURCES
 * and a packet is indicated as RESOURCES (copied), as NDIS does when its
 * own resources run out. */
#define NDIS_MP_PROTOCOL_SENDS 16u
#define NDIS_MP_HELD NDIS_BIND_PACKETS
#define NDIS_STATUS_RESET_START 0x40010004u
#define NDIS_STATUS_RESET_END 0x40010005u
/* An IM virtual miniport sends and answers requests through its lower
 * binding (NDIS_ATTRIBUTE_IGNORE_PACKET_TIMEOUT/REQUEST_TIMEOUT): it is
 * given the engine's pended-work bound instead of the hardware bounds. */
#define NDIS_MP_VIRTUAL_BOUND_US 30000000u
struct ndis_chars32 {
    uint8_t major,minor;
    uint16_t filler;
    uint32_t reserved;
    uint32_t check_hang,disable_irq,enable_irq,halt,handle_irq,initialize,isr;
    uint32_t query,reconfigure,reset,send,set,transfer;
    uint32_t return_packet,send_packets,allocate_complete;
    uint32_t co[6];
    uint32_t cancel_send,pnp,shutdown,reserved51[4];
};
struct ndis_packet32 {
    uint32_t physical_count,total,head,tail,pool,count,flags;
    uint8_t valid,packet_flags;
    uint16_t oob;
    uint32_t miniport_reserved[2],wrapper_reserved[2],reserved[2],protocol_reserved[4];
    uint32_t time_to_send[2],time_received[2],header_size,media_size,media,status;
    uint32_t extension[12];
};
/* Public DDK-visible prefix through SetCompleteHandler. Byte arrays preserve
 * NT5 KTIMER/KDPC layout without importing host compiler pointer alignment. */
struct ndis_block32 {
    uint32_t signature,next,driver,adapter_context;
    struct ndis_nt_string name;
    uint32_t bind,open,reference[2],device;
    uint8_t padding,lock_acquired,pmode,processor;
    uint32_t lock,media_request,interrupt,flags,pnp_flags,list[2];
    uint32_t pending_packet,return_queue,request_buffer,mcast_buffer,primary,wrapper,bus_context,pnp_caps,resources;
    uint8_t timer[72];
    struct ndis_nt_string base_name,symbolic_name;
    uint32_t hang_seconds;
    uint16_t hang_ticks,hang_current;
    uint32_t reset_status,reset_open,filter[4];
    uint32_t indicate_packet,send_complete,send_resources,reset_complete,medium,bus_number,bus_type,adapter_type;
    uint32_t device_object,physical_device,next_device,map_registers,af_list,thread,set_buffer;
    uint16_t set_length,max_send;
    uint32_t fake_status,lock_handler,instance_name,timer_queue,mac_options,pending_request;
    uint32_t max_long,max_short,lookahead,max_lookahead,handle_irq,disable_irq,enable_irq,send_packets,deferred_send;
    uint32_t eth_receive,tr_receive,fddi_receive,eth_complete,tr_complete,fddi_complete;
    uint32_t indicate_status,status_complete,transfer_complete,query_complete,set_complete;
};
enum ndis_mp_state { NDIS_MP_NEW,NDIS_MP_ENTRY,NDIS_MP_REGISTERED,NDIS_MP_INITIALIZING,
                     NDIS_MP_CONFIGURING,NDIS_MP_RUNNING,NDIS_MP_RESETTING,
                     NDIS_MP_HALTING,NDIS_MP_SHUTTING,NDIS_MP_STOPPED,NDIS_MP_FAILED };
struct ndis_mp_ops {
    void *context;
    int (*enqueue)(void *,enum ndis_host_kind,uint32_t,unsigned,const uint32_t *,uint32_t *);
    int (*result)(void *,uint32_t,uint32_t *);
    int (*interrupt)(void *,bool install,uint32_t isr,uint32_t dpc);
    void (*link)(void *,bool carrier);
    void (*record)(void *,const char *);
};
struct ndis_mp_tx {
    uint32_t packet,buffer,mdl,sg,token,callback;
    uint64_t deadline;
    unsigned slot;
    bool live,submitted,completed,resources;
};
struct ndis_miniport {
    struct ndis_nt_runtime *nt;
    struct ndis_channel *channel;
    struct ndis_mp_ops ops;
    struct ndis_chars32 chars;
    enum ndis_mp_state state;
    uint32_t generation,wrapper,adapter,config,context,scratch,control_buffer;
    uint32_t lifecycle,hang_token,hang_seconds,attributes,interrupt_object;
    uint32_t shutdown,shutdown_context,unload;
    bool shutdown_issued,shutdown_complete; /* terminal callback once per physical/IM adapter */
    /* fx-ndis round 25: the DRIVER_OBJECT DriverEntry received (the unload
     * handler's argument) and whether the stop came from MiniportHalt (an
     * unload follows) rather than the shutdown handler (Windows powers off
     * without unloading drivers). */
    uint32_t driver_object;bool halted;
    /* fx-ndis round 27 (lead decision 4): below a bus driver, Windows runs
     * the miniport's DriverEntry, then NDIS's AddDevice on the child PDO,
     * then IRP_MN_START_DEVICE, whose NDIS handler forwards the IRP down and
     * only then calls MiniportInitialize (ReactOS 0.4.15 drivers/network/
     * ndis/ndis/miniport.c NdisIAddDevice, NdisIPnPStartDevice). With
     * hold_initialize set, a successful DriverEntry leaves the miniport
     * REGISTERED with entry_done; ndis_mp_initialize queues
     * MiniportInitialize once the child's START succeeded. */
    bool hold_initialize,entry_done;
    /* Round 27 (lead decision 3): below a bus driver a DriverEntry or
     * MiniportInitialize that returns failure is the child device's problem
     * (CM_PROB_FAILED_DRIVER_ENTRY, CM_PROB_FAILED_START), as Windows shows
     * it, not a host fault: the miniport is STOPPED with entry_failed or
     * init_failed and the bus keeps running. A hang or a crash still is. */
    bool entry_failed,init_failed;
    uint32_t entry_status;                /* round 33: DriverEntry's status when entry_failed (0: no registration) */
    unsigned raw_irq;
    bool isa_interrupt,isa_latched,interrupt_shared;
    uint64_t hang_due,request_due;
    uint32_t tx_consumed,rx_published,rx_credit[NDIS_RING_SLOTS];
    struct ndis_mp_tx tx[NDIS_RING_SLOTS];
    struct { uint32_t packet,token;bool live; } returns[NDIS_RING_SLOTS];
    /* fx-ndis round 20: queued MiniportAllocateComplete calls; the physical
     * address record is freed once the call returned. */
    struct { uint32_t record,token;bool live; } allocations[NDIS_RING_SLOTS];
    struct {
        uint32_t oid,bytes,status,written,needed,callback;
        bool live,set,pending,completed;
    } control;
    unsigned startup_oid;
    uint32_t supported[NDIS_CONTROL_BYTES/4];unsigned supported_count;
    uint32_t mtu,total,lookahead,filter,multicast_limit,link_speed,mac_options,max_sends;
    uint32_t medium,interface_type;
    uint32_t irda_turnaround,irda_bofs,irda_speeds[32];unsigned irda_speed_count;
    bool irda_busy;
    uint32_t irda_tx_bofs,irda_tx_turnaround,irda_speed_target;
    bool irda_speed_pending;int irda_speed_error;
    uint8_t receive_frame[NDIS_RING_FRAME]; /* copied RX, off the bounded kernel stack */
    uint8_t address[6],permanent[6];
    bool attributes_set,serialized,tx_blocked,carrier,status_pending,status_carrier;
    bool admin_disabled,admin_transition;
    /* fx-ndis round 32 (agent H): a team's first adapter halted alone by a
     * Disable (MiniportHalt, its protocols unbound) while the group's other
     * adapters keep running; its driver registration stays valid for them. */
    bool admin_halted;
    /* fx-ndis round 32 (agent H): this adapter's own map registers in the
     * host's table (nt_runtime.h map_range): first index and count. */
    unsigned map_base,map_count;
    bool remove_requested; /* NdisMRemoveMiniport (fx-ndis round 19) */
    bool reset_pending,reset_completed,addressing_reset,sg;
    uint32_t reset_result;
    uint64_t counter_due,counters[5];
    uint8_t counter_width[5];
    unsigned counter_next;
    bool counter_request;
    unsigned power_phase; /* 0 running, 1 drain, 2 query, 3 D3, 4 asleep, 5 D0 */
    int power_error;
    /* callback: fx-ndis round 32 (agent H) an NdisIMQueueMiniportCallback
     * routine run in place (the caller then sees NDIS_STATUS_SUCCESS). */
    struct { struct trap_frame frame;uint32_t token;uint8_t irql;bool active,parked,sync,callback; } call[NDIS_HOST_DEPTH];
    struct { uint32_t packet,buffer,mdl,callback,context,bytes;uint8_t header[14];bool live,pending,completed;uint32_t status,transferred; } transfer;
    /* fx-ndis round 30: the upper edge. engine/engine_adapter: the binding
     * engine and this adapter's index there (-1 while not offered to
     * protocols); netif: this miniport feeds the host's channel (the native
     * netif, CiukiOS's own TCP/IP binding); virtual_adapter: the virtual
     * miniport of an IM instance (layered characteristics, no hardware). */
    struct ndis_binding *engine;
    int engine_adapter;
    bool netif,virtual_adapter;
    bool netif_yield;                     /* stop taking netif frames: the channel moves to another miniport */
    uint32_t instance_name;               /* virtual: the instance's UNICODE_STRING (host pool) */
    struct ndis_mp_ptx {
        uint32_t packet,array,callback,status;
        uint64_t deadline;
        bool live,submitted,completed;
    } ptx[NDIS_MP_PROTOCOL_SENDS];
    struct { uint32_t packet;bool live,returned; } held[NDIS_MP_HELD];
    /* A protocol request waiting for the control slot (the engine submits
     * one per adapter at a time), the live control request's owner and
     * buffer, and a protocol reset waiting for the adapter to be idle. */
    struct { uint32_t oid,buffer,bytes;bool live,set; } preq;
    bool control_protocol;
    uint32_t control_va;
    bool reset_wanted,reset_protocol;
    /* fx-ndis round 32 (teams, round 31 lead decision 1): another adapter
     * of the host's miniport driver (ndis_mp_adapter), with its own
     * NdisMPciAssignResources list, NdisMGetDeviceProperty objects and
     * CM_RESOURCE_LISTs (the host's first adapter keeps the services' and
     * the runtime's). */
    bool team_member;
    uint32_t member_resource_list,member_raw,member_translated,member_pdo,member_fdo;
    /* fx-ndis round 33 (decision 4a, mixed-driver teams): a registration
     * record of another miniport driver of the host (upper.h driver[]): its
     * own NdisMInitializeWrapper is open (the host's first driver keeps
     * ndis_services.wrapper_open). */
    bool wrapper_open;
};
int ndis_mp_init(struct ndis_miniport *,struct ndis_nt_runtime *,struct ndis_channel *,const struct ndis_mp_ops *);
int ndis_mp_start(struct ndis_miniport *,uint32_t driver_object,uint32_t registry_path);
/* Select the installed adapter's medium before DriverEntry/Initialize. */
int ndis_mp_medium(struct ndis_miniport *,uint32_t medium);
/* Serialized IrLAP baud change. 1 submitted, 0 busy, -1 unsupported. */
int ndis_mp_irda_speed(struct ndis_miniport *,uint32_t speed);
/* fx-ndis round 33 (decision 4a): DriverEntry(DriverObject, RegistryPath)
 * of another miniport driver image loaded into the host (a module), at
 * entry, on a fresh record that only holds that driver's registration
 * (NdisMInitializeWrapper, NdisMRegisterMiniport, NdisMRegisterUnloadHandler),
 * as NDIS keeps one NDIS_M_DRIVER_BLOCK per driver (ReactOS 0.4.15
 * drivers/network/ndis/ndis/miniport.c NdisInitializeWrapper,
 * NdisMRegisterMiniport). The record never becomes an adapter: a successful
 * DriverEntry leaves it REGISTERED with entry_done (hold_initialize); a
 * failure, or a return without a registration, leaves it STOPPED with
 * entry_failed, the problem of that driver's adapters only (Windows'
 * CM_PROB_FAILED_DRIVER_ENTRY). A hang or a crash is the host's fault. */
int ndis_mp_driver_start(struct ndis_miniport *,uint32_t entry,uint32_t driver_object,uint32_t registry_path);
uint32_t ndis_mp_register(struct ndis_miniport *,uint32_t address,uint32_t bytes);
/* Round 27: MiniportInitialize after a held DriverEntry (entry_done). */
int ndis_mp_initialize(struct ndis_miniport *);
/* fx-ndis round 32 (agent H): the first adapter's block after a Disable's
 * MiniportHalt (admin_halted) started again by Enable, as the PnP manager
 * starts the device again: the driver's registration (characteristics,
 * DRIVER_OBJECT, unload handler, the block's and wrapper's handles) is kept,
 * every adapter-instance field reset as ndis_mp_init leaves it, the block
 * rewritten, then MiniportInitialize queued (a failure is the adapter's own
 * problem: init_failed). 1 queued. */
int ndis_mp_readapt(struct ndis_miniport *);
int ndis_mp_attributes(struct ndis_miniport *,uint32_t context,uint32_t hang,uint32_t flags,uint32_t bus);
int ndis_mp_irq(struct ndis_miniport *,uint32_t object,uint32_t vector,uint32_t level,bool isr,bool shared,uint32_t mode);
void ndis_mp_poll(struct ndis_miniport *);
bool ndis_mp_power_ready(struct ndis_miniport *);
int ndis_mp_power(struct ndis_miniport *, bool suspend);
int ndis_mp_oid(struct ndis_miniport *,bool set,uint32_t oid,const void *,uint32_t bytes);
int ndis_mp_oid_complete(struct ndis_miniport *,bool set,uint32_t status);
/* fx-ndis round 20: queue MiniportAllocateComplete(context, va, &pa, length,
 * Context) at DISPATCH_LEVEL; pa_record is the host-owned PHYSICAL_ADDRESS. */
int ndis_mp_allocate_complete(struct ndis_miniport *,uint32_t va,uint32_t pa_record,uint32_t length,uint32_t context);
int ndis_mp_send_complete(struct ndis_miniport *,uint32_t packet,uint32_t status);
int ndis_mp_send_resources(struct ndis_miniport *);
int ndis_mp_receive(struct ndis_miniport *,const uint32_t *,unsigned count);
int ndis_mp_lookahead(struct ndis_miniport *,uint32_t context,uint32_t header,unsigned header_bytes,uint32_t lookahead,unsigned lookahead_bytes,unsigned packet_bytes);
int ndis_mp_transfer_complete(struct ndis_miniport *,uint32_t packet,uint32_t status,unsigned transferred);
int ndis_mp_reset(struct ndis_miniport *);
int ndis_mp_reset_complete(struct ndis_miniport *,uint32_t status,bool addressing_reset);
int ndis_mp_halt(struct ndis_miniport *);
/* NdisMRemoveMiniport: record the request; the installed-adapter worker
 * halts the adapter outside the miniport's own call. */
int ndis_mp_remove(struct ndis_miniport *);
int ndis_mp_shutdown(struct ndis_miniport *);
void ndis_mp_fault(struct ndis_miniport *,const char *);
void ndis_mp_status(struct ndis_miniport *,uint32_t status,bool complete);
int ndis_mp_inline(struct ndis_miniport *,uint32_t function,unsigned,const uint32_t *,bool synchronize);
/* fx-ndis round 32 (agent H): NdisIMQueueMiniportCallback's routine run in
 * place at DISPATCH_LEVEL inside the caller's host call (parked like
 * NdisMSynchronizeWithInterrupt); the caller resumes with
 * NDIS_STATUS_SUCCESS once it returned. 1 started; 0 when it cannot run now
 * (no host call, no nested depth left, a synchronized section). */
int ndis_mp_inline_callback(struct ndis_miniport *,uint32_t fn,const uint32_t args[2]);
int ndis_mp_park(struct ndis_miniport *,struct trap_frame *);
int ndis_mp_resume(struct ndis_miniport *,struct trap_frame *);
uint32_t ndis_mp_packet_alloc(struct ndis_miniport *,uint32_t pool,unsigned protocol_bytes);
int ndis_mp_packet_free(struct ndis_miniport *,uint32_t packet);
/* The packet's stack location, 0 for a descriptor this host did not allocate
 * or that is neither the driver's live packet object nor a host-owned one. */
uint32_t ndis_mp_packet_stack(struct ndis_miniport *,uint32_t packet,bool driver_object);
/* fx-ndis round 30: the lower edge a protocol sees (the engine's
 * ndis_bind_ops send/request/reset/returned for this adapter). send and
 * request answer NDIS_PENDING and complete through ndis_bind_send_complete /
 * ndis_bind_request_complete; reset answers PENDING (ndis_bind_reset_complete)
 * or NDIS_BIND_RESET_IN_PROGRESS. */
uint32_t ndis_mp_protocol_send(struct ndis_miniport *,uint32_t packet);
uint32_t ndis_mp_protocol_request(struct ndis_miniport *,bool set,uint32_t oid,uint32_t buffer,uint32_t bytes);
uint32_t ndis_mp_protocol_reset(struct ndis_miniport *);
void ndis_mp_protocol_returned(struct ndis_miniport *,uint32_t packet);
/* The virtual miniport of an IM instance: the layered characteristics the
 * engine validated (host copy, bytes), then MiniportInitialize with the
 * instance's configuration context. */
int ndis_mp_layered(struct ndis_miniport *,uint32_t characteristics,uint32_t bytes);
/* NdisMIndicateStatus with its buffer (forwarded to bound protocols). */
void ndis_mp_status_buffer(struct ndis_miniport *,uint32_t status,uint32_t buffer,uint32_t bytes,bool complete);
/* No protocol work is outstanding on this adapter (sends, held packets,
 * a request or a reset). */
bool ndis_mp_protocol_idle(const struct ndis_miniport *);
/* fx-ndis round 32 (teams): MiniportInitialize of the driver's registered
 * characteristics (NdisMRegisterMiniport ran once, in driver's DriverEntry)
 * on this freshly initialized block, as NDIS calls it for each adapter of
 * the driver (ReactOS 0.4.15 drivers/network/ndis/ndis/miniport.c
 * NdisIAddDevice: one LOGICAL_ADAPTER per device on the driver's
 * MiniportList; NdisIPnPStartDevice: MiniportInitialize with that
 * adapter's handle). Its failure is the adapter's own problem (STOPPED with
 * init_failed), not the host's; a hang or a crash still is. */
int ndis_mp_adapter(struct ndis_miniport *,const struct ndis_miniport *driver);
/* Moves the host channel (netif) from one miniport to the other with its
 * ring cursors; from must have no channel transmit in flight. */
int ndis_mp_netif_handover(struct ndis_miniport *from,struct ndis_miniport *to);
#endif
