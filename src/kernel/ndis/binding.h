/* NDIS protocol and intermediate-driver binding engine (fx-ndis round 29,
 * lead decision 1: Intel ANS). All addresses are host-process VAs; no
 * foreign function runs in the kernel: every protocol or IM handler is a
 * queued call whose result is collected by token, as miniport.c does.
 *
 * Sources (copies in build/codex/r29/):
 *   ReactOS 0.4.15 drivers/network/ndis/ndis/protocol.c: NdisRegisterProtocol
 *     (version/size checks, upcased name), ndisBindMiniportsToProtocol (the
 *     Linkage\Bind list, else every adapter; already-bound adapters skipped;
 *     SystemSpecific1 = Services\<adapter>\Parameters\<protocol>),
 *     NdisOpenAdapter (ADAPTER_NOT_FOUND, medium selection,
 *     UNSUPPORTED_MEDIA, open-block handlers "some NDIS macros require"),
 *     ProRequest, ProSend, NdisReEnumerateProtocolBindings;
 *   ReactOS 0.4.15 drivers/network/ndis/ndis/miniport.c:
 *     MiniIndicateReceivePacket (ReceivePacketHandler unless the packet's
 *     status is NDIS_STATUS_RESOURCES, else ReceiveHandler with the header
 *     and lookahead; per-packet reference counts; ReturnPacket when the last
 *     reference goes), NdisReturnPackets;
 *   ReactOS 0.4.15 drivers/network/ndis/ndis/50stubs.c: the NdisIM* calls are
 *     unimplemented there, so their behaviour follows Microsoft's reference
 *     (windows-driver-docs-ddi, ndis/nf-ndis-ndisim*.md): Initialize starts
 *     the virtual miniport's initialization, MiniportInitialize runs once the
 *     device is started (possibly later), NDIS_STATUS_NOT_ACCEPTED when the
 *     instance was already initialized; Cancel succeeds only before
 *     MiniportInitialize; DeInitialize halts an initialized instance;
 *     NdisIMAssociateMiniport links the driver's two edges;
 *     NdisReEnumerateProtocolBindings binds the configured, unbound adapters;
 *   Open Watcom 2.0 h/nt/ddk/ndis.h: NdisSend/NdisSendPackets/NdisTransferData
 *     are macros through the NDIS_OPEN_BLOCK's SendHandler,
 *     SendPacketsHandler and TransferDataHandler with its BindingHandle.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_BINDING_H
#define CIUKI_NDIS_BINDING_H
#include <stdbool.h>
#include <stdint.h>
#include "userhost.h"
#define NDIS_BIND_SUCCESS 0u
#define NDIS_BIND_PENDING 0x103u
#define NDIS_BIND_NOT_ACCEPTED 0x00010003u
#define NDIS_BIND_FAILURE 0xc0000001u
#define NDIS_BIND_RESOURCES 0xc000009au
#define NDIS_BIND_NOT_SUPPORTED 0xc00000bbu
#define NDIS_BIND_CLOSING 0xc0010002u
#define NDIS_BIND_BAD_VERSION 0xc0010004u
#define NDIS_BIND_BAD_CHARACTERISTICS 0xc0010005u
#define NDIS_BIND_ADAPTER_NOT_FOUND 0xc0010006u
#define NDIS_BIND_RESET_IN_PROGRESS 0xc001000du
#define NDIS_BIND_UNSUPPORTED_MEDIA 0xc0010019u
#define NDIS_BIND_ADAPTER_NOT_READY 0xc0010011u
/* NDIS_PROTOCOL_CHARACTERISTICS, i386 (ndis.h NDIS30/40/50_PROTOCOL_
 * CHARACTERISTICS): 56, 76 and 108 bytes. */
struct ndis_proto_chars32 {
    uint8_t major,minor;
    uint16_t filler;
    uint32_t flags;
    uint32_t open_complete,close_complete,send_complete,transfer_complete,reset_complete,request_complete;
    uint32_t receive,receive_complete,status,status_complete;
    uint16_t name_length,name_maximum;uint32_t name_buffer;
    uint32_t receive_packet,bind,unbind,pnp,unload;
    uint32_t reserved[4];
    uint32_t co_send_complete,co_status,co_receive_packet,co_af_notify;
};
/* NDIS_OPEN_BLOCK's public prefix (NDIS_COMMON_OPEN_BLOCK without the
 * NDIS_WRAPPER fields), i386: 108 bytes. */
struct ndis_open32 {
    uint32_t mac_handle,binding_handle,miniport_handle,protocol_handle,protocol_context;
    uint32_t miniport_next,protocol_next,adapter_context;
    uint8_t reserved1,reserved2,reserved3,reserved4;
    uint32_t bind_device_name,reserved5,root_device_name;
    uint32_t send,transfer,send_complete,transfer_complete,receive,receive_complete,wan_receive;
    uint32_t request_complete,receive_packet,send_packets,reset,request,reset_complete,status,status_complete;
};
/* NDIS_REQUEST (NDIS 5, i386): MacReserved[16], RequestType, DATA union,
 * NdisReserved[36], ProtocolReserved[16], MiniportReserved[8]: 100 bytes. */
struct ndis_request32 {
    uint8_t mac_reserved[16];
    uint32_t type;
    uint32_t oid,buffer,length,done,needed;
    uint8_t ndis_reserved[36],protocol_reserved[16],miniport_reserved[8];
};
/* NET_PNP_EVENT, i386: NetEvent, Buffer, BufferLength, 16 reserved words. */
#define NDIS_NET_EVENT_SET_POWER 0u
#define NDIS_NET_EVENT_QUERY_POWER 1u
#define NDIS_NET_EVENT_QUERY_REMOVE 2u
#define NDIS_NET_EVENT_CANCEL_REMOVE 3u
#define NDIS_NET_EVENT_RECONFIGURE 4u
#define NDIS_NET_EVENT_BIND_LIST 5u
#define NDIS_NET_EVENT_BINDS_COMPLETE 6u
#define NDIS_NET_EVENT_PNP_CAPABILITIES 7u
#define NDIS_PNP_EVENT_BYTES 76u
/* Engine capacities. A host holds one PCI function's adapter and the
 * virtual miniports its IM driver creates over it; these bound what one
 * host can describe, not what a driver may ask (beyond them a call answers
 * NDIS_STATUS_RESOURCES, as Windows does when its pool is exhausted). */
#define NDIS_BIND_PROTOCOLS 4u
#define NDIS_BIND_ADAPTERS 16u
#define NDIS_BIND_OPENS 64u
#define NDIS_BIND_CALLS 64u
#define NDIS_BIND_REQUESTS 16u
#define NDIS_BIND_PACKETS 64u
#define NDIS_BIND_INSTANCES 8u
#define NDIS_BIND_NAME 80u           /* "\Device\{GUID}" and protocol names, ASCII */
#define NDIS_BIND_CALL_US 5000000u   /* a handler that does not return in 5 s hangs */
#define NDIS_BIND_PENDING_US 30000000u /* a pended bind/unbind/close must complete in 30 s */
enum ndis_bind_call_kind {
    NDIS_BC_NONE,NDIS_BC_BIND,NDIS_BC_UNBIND,NDIS_BC_PNP,NDIS_BC_OPEN_COMPLETE,NDIS_BC_CLOSE_COMPLETE,
    NDIS_BC_REQUEST_COMPLETE,NDIS_BC_SEND_COMPLETE,NDIS_BC_RECEIVE_PACKET,NDIS_BC_RECEIVE,
    NDIS_BC_RECEIVE_COMPLETE,NDIS_BC_STATUS,NDIS_BC_STATUS_COMPLETE,NDIS_BC_RESET_COMPLETE
};
struct ndis_bind_ops {
    void *context;
    int (*read)(void *,uint32_t at,void *out,uint32_t bytes);
    int (*write)(void *,uint32_t at,const void *in,uint32_t bytes);
    uint32_t (*alloc)(void *,uint32_t bytes);           /* host pool, zeroed; 0 when exhausted */
    int (*free)(void *,uint32_t at);
    uint64_t (*now)(void *);                            /* microseconds */
    bool (*executable)(void *,uint32_t function);       /* inside a loaded image's code */
    int (*enqueue)(void *,enum ndis_host_kind,uint32_t function,unsigned argc,const uint32_t *args,uint32_t *token);
    int (*result)(void *,uint32_t token,uint32_t *value);
    void (*fault)(void *,const char *why);              /* contained fault: the host stops */
    void (*record)(void *,const char *what);            /* optional */
    /* The adapter's lower edge (the miniport that owns it). send and
     * request return an NDIS status; NDIS_BIND_PENDING completes through
     * ndis_bind_send_complete / ndis_bind_request_complete. returned: every
     * protocol gave the indicated packet back. */
    uint32_t (*send)(void *,unsigned adapter,uint32_t packet);
    uint32_t (*request)(void *,unsigned adapter,bool set,uint32_t oid,uint32_t buffer,uint32_t bytes,
                        uint32_t *done,uint32_t *needed);
    uint32_t (*reset)(void *,unsigned adapter);
    void (*returned)(void *,unsigned adapter,uint32_t packet);
    /* IM virtual miniports: start runs MiniportInitialize of the layered
     * characteristics on a new miniport block for that instance (the second
     * adapter model; the instance's upper edge is the host's netif) and
     * returns 1 when queued; halt queues its MiniportHalt. */
    int (*instance_start)(void *,unsigned instance,uint32_t characteristics,uint32_t bytes,uint32_t device_context);
    int (*instance_halt)(void *,unsigned instance);
    /* The open block's handler veneers (the host's NDIS service page):
     * SendHandler, SendPacketsHandler, TransferDataHandler, ResetHandler,
     * RequestHandler. */
    uint32_t open_send,open_send_packets,open_transfer,open_reset,open_request;
};
struct ndis_bind_protocol {
    bool live,binding_pass,binds_complete_sent,deregistered;
    bool vxd;                           /* original Win9x service ABI, not PELDR/NT */
    uint32_t handle;                     /* host block, the NdisProtocolHandle */
    struct ndis_proto_chars32 chars;
    unsigned chars_bytes;
    char name[NDIS_BIND_NAME];           /* upcased, as RtlUpcaseUnicodeString */
    int im_driver;                       /* NdisIMAssociateMiniport: the layered driver, -1 none */
    /* Linkage\Bind (REG_MULTI_SZ), when the protocol is configured: the
     * adapters to bind, in order; empty: every adapter (ReactOS). */
    char bind_list[NDIS_BIND_ADAPTERS][NDIS_BIND_NAME];
    unsigned bind_count;
    /* fx-ndis round 32: the driver that registered it (0 the host's own
     * image, 1+c component c: ndis_bind_protocol_owner), and its removal in
     * progress (ndis_bind_owner_release: no new bind is queued). */
    uint8_t owner;
    bool unloading;
};
struct ndis_bind_adapter {
    bool live,running,virtual_adapter;
    char name[NDIS_BIND_NAME];           /* "\Device\{GUID}" */
    uint32_t medium,block,context,name_string; /* name_string: host UNICODE_STRING */
    int instance;                         /* the IM instance it is, -1 */
};
/* Optional independent lower edge, used by a full MAC. All accepted
 * asynchronous operations complete through the binding engine; a protocol
 * open gets a separate MAC binding instead of sharing the native netif. */
struct ndis_bind_lower_ops {
    bool (*applies)(void *,unsigned adapter);
    uint32_t (*open)(void *,uint32_t binding,unsigned adapter,const uint32_t *media,unsigned count,uint32_t options,uint32_t addressing);
    uint32_t (*close)(void *,uint32_t binding);
    uint32_t (*send)(void *,uint32_t binding,uint32_t packet);
    uint32_t (*request)(void *,uint32_t binding,uint32_t request);
    uint32_t (*reset)(void *,uint32_t binding);
};
enum ndis_open_state { NDIS_OPEN_FREE,NDIS_OPEN_OPENING,NDIS_OPEN_OPEN,NDIS_OPEN_CLOSING,NDIS_OPEN_CLOSED };
struct ndis_bind_open {
    enum ndis_open_state state;
    unsigned protocol,adapter;
    uint32_t block,protocol_context;
    unsigned sends,requests,calls;        /* outstanding work the close waits for */
    bool unbinding,reset,lower_closing,silent_close,lower;
    uint32_t error_out,selected_out;
};
enum ndis_bind_work_state { NDIS_BW_FREE,NDIS_BW_QUEUED,NDIS_BW_CALLED,NDIS_BW_PENDED };
struct ndis_bind_work {                  /* one ProtocolBindAdapter / ProtocolUnbindAdapter */
    enum ndis_bind_work_state state;
    bool unbind,early;                   /* early: completed inside the handler, before it returned */
    bool close_wait;                     /* the unbind returned; the close it pended has not completed */
    uint32_t early_status;
    unsigned protocol,adapter,open;
    uint32_t open_block;                 /* the open an unbind closes (its slot may be reused once freed) */
    uint32_t context,status,device_name,registry_path; /* host records */
    uint64_t due;
};
struct ndis_bind_call {
    enum ndis_bind_call_kind kind;
    uint32_t token,argument;
    unsigned index;                      /* open, work or protocol */
    uint64_t due;
};
/* A protocol can pend a NET_PNP_EVENT, completing it even before its
 * handler returns. Keep the event and binding alive until both halves end. */
struct ndis_bind_pnp {
    bool live,returned,completed;
    unsigned protocol,open;
    uint32_t event,binding,status;
};
struct ndis_bind_request {
    bool live,submitted;
    unsigned open;
    uint32_t request;                    /* the protocol's NDIS_REQUEST */
    bool set;
    uint32_t oid,buffer,length;
};
struct ndis_bind_packet {                /* an indicated receive packet held by protocols */
    bool live;
    unsigned adapter,references,calls;
    uint32_t packet,data,bytes,header;   /* copied frame and actual MAC header for TransferData */
    uint32_t vxd_packet;                /* Win9x view of an NT lower packet, retained through returns */
    bool returned;                       /* status RESOURCES: back to the miniport at once */
};
struct ndis_bind_sent { bool live;unsigned open;uint32_t packet,lower_packet,copy,mdl;bool complete_always; };
enum ndis_instance_state { NDIS_IM_FREE,NDIS_IM_CONFIGURED,NDIS_IM_REQUESTED,NDIS_IM_STARTING,
                           NDIS_IM_RUNNING,NDIS_IM_HALTING,NDIS_IM_FAILED };
struct ndis_bind_instance {              /* a virtual miniport the configuration tool created */
    enum ndis_instance_state state;
    char name[NDIS_BIND_NAME];           /* the instance's device name, matched case-insensitively */
    uint32_t medium,device_context;
    bool started;                         /* the device was started (IRP_MN_START_DEVICE) */
    bool halt_queued;                     /* MiniportHalt queued once nothing is bound above it */
    int adapter;                          /* the adapter it publishes once running, -1 */
    uint32_t block;                       /* round 30: its miniport block from instance_start on */
};
struct ndis_binding {
    struct ndis_bind_ops ops;
    struct ndis_bind_lower_ops lower;
    /* A Win9x packet sent to an NT lower edge needs a REAL tracked MDL,
     * with PFNs and runtime ownership, for QueryBuffer and DMA services.
     * The native owner installs these before any protocol can register. */
    struct {
        void *context;
        uint32_t (*create)(void *,uint32_t buffer,uint32_t bytes);
        int (*destroy)(void *,uint32_t mdl);
    } buffers;
    bool live;
    struct ndis_bind_protocol protocol[NDIS_BIND_PROTOCOLS];
    struct ndis_bind_adapter adapter[NDIS_BIND_ADAPTERS];
    struct ndis_bind_open open[NDIS_BIND_OPENS];
    struct ndis_bind_work work[NDIS_BIND_OPENS];
    struct ndis_bind_call call[NDIS_BIND_CALLS];
    struct ndis_bind_pnp pnp[NDIS_BIND_CALLS];
    struct { bool active; unsigned next; uint32_t code,status; } pnp_pass[NDIS_BIND_ADAPTERS];
    struct ndis_bind_request request[NDIS_BIND_REQUESTS];
    struct ndis_bind_packet packet[NDIS_BIND_PACKETS];
    struct ndis_bind_sent sent[NDIS_BIND_PACKETS];
    struct ndis_bind_instance instance[NDIS_BIND_INSTANCES];
    /* The layered miniport (NdisIMRegisterLayeredMiniport): characteristics
     * copied to host memory for the instances' miniport blocks. */
    struct { bool live;uint32_t handle,wrapper,chars,bytes;int protocol;uint8_t owner; } im;
    bool reset_live[NDIS_BIND_ADAPTERS];  /* a protocol's NdisReset in flight on the adapter */
};
int ndis_bind_init(struct ndis_binding *,const struct ndis_bind_ops *);
/* The host's adapters. index is the caller's adapter number; a virtual
 * adapter is published by the engine itself when an instance runs. */
int ndis_bind_adapter_add(struct ndis_binding *,unsigned index,const char *device_name,uint32_t medium,
                          uint32_t block,uint32_t context);
/* The adapter started (MiniportInitialize succeeded) or stopped. Starting
 * queues ProtocolBindAdapter for each registered protocol configured to
 * bind it; stopping queues ProtocolUnbindAdapter for every open on it. */
int ndis_bind_adapter_running(struct ndis_binding *,unsigned index,bool running);
/* fx-ndis round 32 (teams): a stopped, quiet physical adapter leaves the
 * engine (its slot and name free for a later start). */
int ndis_bind_adapter_remove(struct ndis_binding *,unsigned index);
/* One ordered protocol notification pass, before forwarding QUERY_REMOVE
 * to the lower device stack, or on CANCEL_REMOVE. -EAGAIN while pending,
 * 1 with the aggregate NDIS status, -EIO after a contained fault. */
int ndis_bind_pnp_step(struct ndis_binding *,unsigned adapter,uint32_t code,uint32_t *status);
uint32_t ndis_bind_complete_pnp(struct ndis_binding *,uint32_t status,uint32_t binding,uint32_t event);
/* Linkage\Bind of a protocol service, before or after registration: the
 * adapters it binds, as a REG_MULTI_SZ in ASCII ("a\0b\0\0"). */
int ndis_bind_protocol_linkage(struct ndis_binding *,const char *name,const char *multi_sz,unsigned bytes);
/* Virtual-miniport instances the configuration tool created (the
 * iANSMiniport instance keys): name, medium, and whether PnP started it. */
int ndis_bind_instance_add(struct ndis_binding *,const char *device_name,uint32_t medium);
int ndis_bind_instance_started(struct ndis_binding *,const char *device_name,bool started);
/* Services (arguments are the driver's, read from its stack). Each returns
 * the value the export returns (NDIS status or VOID 0); Status outputs are
 * written by the engine. */
uint32_t ndis_bind_register_protocol(struct ndis_binding *,uint32_t status_out,uint32_t handle_out,uint32_t chars,uint32_t bytes);
/* Original NDIS.VXD 0029 table (two-byte packing AND reordered fields).
 * Names, bind callback strings, open blocks and buffers retain that ABI. */
uint32_t ndis_bind_vxd_register_protocol(struct ndis_binding *,uint32_t status_out,uint32_t handle_out,uint32_t chars,uint32_t bytes);
bool ndis_bind_vxd_open(const struct ndis_binding *,uint32_t binding);
uint32_t ndis_bind_deregister_protocol(struct ndis_binding *,uint32_t status_out,uint32_t handle);
uint32_t ndis_bind_open_adapter(struct ndis_binding *,const uint32_t a[11]);
uint32_t ndis_bind_close_adapter(struct ndis_binding *,uint32_t status_out,uint32_t binding);
int ndis_bind_lower_open_complete(struct ndis_binding *,uint32_t binding,uint32_t status,uint32_t open_error,uint32_t selected);
int ndis_bind_lower_close_complete(struct ndis_binding *,uint32_t binding,uint32_t status);
/* Full-MAC indications are addressed to the receiving binding. frame is a
 * host-pool copy; this function copies it before returning. TransferData in
 * ProtocolReceive reads that retained copy, never stale MAC lookahead. */
int ndis_bind_receive_frame(struct ndis_binding *,uint32_t binding,uint32_t frame,uint32_t bytes,uint32_t header_bytes);
int ndis_bind_receive_complete(struct ndis_binding *,uint32_t binding);
int ndis_bind_status_binding(struct ndis_binding *,uint32_t binding,uint32_t status,uint32_t buffer,uint32_t bytes,bool complete);
uint32_t ndis_bind_complete_bind(struct ndis_binding *,uint32_t context,uint32_t status,uint32_t open_status);
uint32_t ndis_bind_complete_unbind(struct ndis_binding *,uint32_t context,uint32_t status);
/* NdisRequest/NdisReset write *Status (status_out 0: none, the open
 * block's RequestHandler/ResetHandler form) and return the same status. */
uint32_t ndis_bind_request_service(struct ndis_binding *,uint32_t status_out,uint32_t binding,uint32_t request);
uint32_t ndis_bind_reset_service(struct ndis_binding *,uint32_t status_out,uint32_t binding);
/* Open-block handlers: SendHandler(BindingHandle, Packet),
 * SendPacketsHandler(NdisBindingHandle, PacketArray, Count),
 * TransferDataHandler(BindingHandle, MacReceiveContext, ByteOffset,
 * BytesToTransfer, Packet, BytesTransferred). */
uint32_t ndis_bind_send(struct ndis_binding *,uint32_t binding,uint32_t packet);
uint32_t ndis_bind_send_packets(struct ndis_binding *,uint32_t binding,uint32_t array,uint32_t count);
/* TransferData copies from the packet being indicated (MacReceiveContext)
 * into the protocol's packet synchronously; a miniport that indicates only
 * a lookahead (NdisMEthIndicateReceive) below a protocol is not served yet. */
uint32_t ndis_bind_transfer(struct ndis_binding *,const uint32_t a[6]);
uint32_t ndis_bind_return_packets(struct ndis_binding *,uint32_t array,uint32_t count);
uint32_t ndis_bind_get_received_packet(struct ndis_binding *,uint32_t binding,uint32_t mac_context);
uint32_t ndis_bind_reenumerate(struct ndis_binding *,uint32_t protocol);
uint32_t ndis_bind_im_register(struct ndis_binding *,uint32_t wrapper,uint32_t chars,uint32_t bytes,uint32_t handle_out);
uint32_t ndis_bind_im_deregister(struct ndis_binding *,uint32_t handle);
uint32_t ndis_bind_im_associate(struct ndis_binding *,uint32_t driver,uint32_t protocol);
uint32_t ndis_bind_im_initialize(struct ndis_binding *,uint32_t driver,uint32_t name,uint32_t device_context);
uint32_t ndis_bind_im_cancel(struct ndis_binding *,uint32_t driver,uint32_t name);
uint32_t ndis_bind_im_deinitialize(struct ndis_binding *,uint32_t miniport_block);
uint32_t ndis_bind_im_device_context(struct ndis_binding *,uint32_t miniport_block);
uint32_t ndis_bind_im_binding_context(struct ndis_binding *,uint32_t binding);
uint32_t ndis_bind_im_notify_pnp(struct ndis_binding *,uint32_t miniport_block,uint32_t event);
/* The instance's MiniportInitialize finished (block: its miniport block)
 * or its MiniportHalt returned. */
int ndis_bind_instance_initialized(struct ndis_binding *,unsigned instance,uint32_t block,uint32_t status);
int ndis_bind_instance_halted(struct ndis_binding *,unsigned instance);
/* Round 30: the instance's miniport block as soon as instance_start made it,
 * so NdisIMGetDeviceContext works inside MiniportInitialize (the DDK
 * passthru sample calls it there). */
int ndis_bind_instance_block(struct ndis_binding *,unsigned instance,uint32_t block);
/* Lower-edge events from an adapter's miniport. */
int ndis_bind_indicate_packets(struct ndis_binding *,unsigned adapter,const uint32_t *packets,unsigned count);
/* Round 30: the same with packets indicated as NDIS_STATUS_RESOURCES
 * (copy_mask bit n for packets[n], count <= 64), and the number of usable
 * opens on an adapter (0: no protocol is bound to it). */
int ndis_bind_indicate_packets_ex(struct ndis_binding *,unsigned adapter,const uint32_t *packets,unsigned count,uint64_t copy_mask);
int ndis_bind_adapter_opens(const struct ndis_binding *,unsigned adapter);
/* Nothing of the engine's refers to the adapter any more: no open (closing
 * ones included), no bind or unbind work, no held packet, no reset. */
bool ndis_bind_adapter_quiet(const struct ndis_binding *,unsigned adapter);
int ndis_bind_send_complete(struct ndis_binding *,unsigned adapter,uint32_t packet,uint32_t status);
int ndis_bind_request_complete(struct ndis_binding *,unsigned adapter,uint32_t status,uint32_t done,uint32_t needed);
int ndis_bind_reset_complete(struct ndis_binding *,unsigned adapter,uint32_t status);
int ndis_bind_status(struct ndis_binding *,unsigned adapter,uint32_t status,uint32_t buffer,uint32_t bytes,bool complete);
/* Collects results, starts queued work, enforces deadlines. 0 idle,
 * -EAGAIN work in flight, -EIO a contained fault. */
int ndis_bind_poll(struct ndis_binding *);
/* No call, bind, request or held packet is outstanding. */
bool ndis_bind_idle(const struct ndis_binding *);
/* Index of the open behind a binding handle, -1 when it is none of ours. */
int ndis_bind_open_index(const struct ndis_binding *,uint32_t binding);
/* ---- fx-ndis round 32: unloading one driver's protocols (decision 4,
 * hot binding) ----
 * Microsoft, NDIS 5.1 "Registering the ProtocolXxx Functions of a
 * Connectionless Protocol Driver": "NDIS calls ProtocolUnload in response
 * to a user request to uninstall a protocol driver. NDIS calls
 * ProtocolUnload after calling ProtocolUnbindAdapter once for each bound
 * adapter." The NDIS 6 successor (ProtocolUninstall) keeps the order and
 * adds that it runs "before the system actually unloads the driver", i.e.
 * before DriverObject->DriverUnload (an IM driver's MiniportDriverUnload).
 * The NT 4.0 DDK says NT 4 protocols set UnloadHandler to NULL (it was not
 * called there); the pack's drivers are NDIS 4.0/5.x and follow 5.1.
 *
 * owner: 0 the host's own image, 1+c component c (ndis_services.h). The
 * services record it from the DriverEntry running at registration
 * (protocol_owner, im_owner). release: owner's protocols take no new bind,
 * queued binds are dropped, every open gets ProtocolUnbindAdapter, and the
 * running virtual miniports of owner's layered miniport are deinitialized
 * as NdisIMDeInitializeDeviceInstance does (their bindings go first, then
 * MiniportHalt). quiet: nothing of owner's remains bound, queued, called or
 * starting. unloads: the UnloadHandler of each of owner's protocols still
 * registered, in slot order (NDIS 4.0+ characteristics only; 0 entries
 * skipped), the count. drop: after the driver's own unload routine, the
 * registrations it left behind are removed (its code is going; NDIS
 * cannot call it again) and its layered miniport forgotten; the count
 * dropped. */
int ndis_bind_protocol_owner(struct ndis_binding *,uint32_t handle,unsigned owner);
int ndis_bind_im_owner(struct ndis_binding *,uint32_t handle,unsigned owner);
int ndis_bind_owner_release(struct ndis_binding *,unsigned owner);
bool ndis_bind_owner_quiet(const struct ndis_binding *,unsigned owner);
unsigned ndis_bind_owner_unloads(const struct ndis_binding *,unsigned owner,uint32_t out[NDIS_BIND_PROTOCOLS]);
unsigned ndis_bind_owner_drop(struct ndis_binding *,unsigned owner);
#endif
