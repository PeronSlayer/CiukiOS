/* Trusted adapter/task integration. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_NATIVE_H
#define CIUKI_NDIS_NATIVE_H
#include "userhost_kernel.h"
#include "user_memory.h"
#include "channel.h"
#include "nt_services.h"
#include "ndis_services.h"
#include "upper.h"
#include "sysdma.h"
#include "isa_kernel.h"
#include "fullmac_native.h"
struct ndis_native;
struct ndis_system_vm_native;
/* fx-ndis round 24: an export driver loaded into the host before the driver
 * that imports it (ntimage.h module set, Windows' MiResolveImageReferences):
 * its image, its own user-memory record (the host's address space, its own
 * execution base and pages) and its own flag table. Boot-pinned storage the
 * caller owns; retained with the host when the host is retained. */
struct ndis_native_module {
    struct ntimage image;
    struct ndis_user_memory memory;
    struct ndis_flag_table flags;
    char name[NDIS_MODULE_NAME];
};
struct ndis_native_module_source { const char *name;const void *file;uint32_t bytes;struct ndis_native_module *module; };
/* Export drivers sit 16 MiB above the driver's base, 8 MiB apart (each
 * image at most NDIS_IMAGE_LIMIT), below the runtime. */
#define NDIS_MODULE_OFFSET 0x01000000u
#define NDIS_MODULE_STRIDE 0x00800000u
/* fx-ndis round 24: routines one host may chain on its interrupt line.
 * Round 32 (teams): eight, one NDIS MiniportISR per team member besides
 * the KSERVICE routines (dpc_owed is one bit per entry). */
#define NDIS_NATIVE_ISRS 8u
/* fx-ndis round 32 (round 31 lead decision 1): the physical adapters one
 * team host holds, the first included. Bounded by what one host can
 * describe (six I/O port ranges, NDIS_HOST_MAPS memory views, the binding
 * engine's adapters beside the IM's virtual miniports). */
#define NDIS_TEAM_MEMBERS 8u
struct ndis_native;
/* A team member beside the host's first adapter: its PCI function, the
 * resource description measured at enumeration, the interrupt line's claim
 * (the host's own when both share one line), and its miniport block (upper.h
 * member k). Hardware operations the host performs for the whole host (INTx
 * mask, cause, the stop fence, the line's quarantine) cover every member. */
struct ndis_native_member {
    struct ndis_native *native;
    struct pci_func pci;
    const struct ndis_hardware *hardware;
    int irq_claim;gen_t irq_generation;
    bool own_line;                          /* a line other than the host's: its own chain entry */
    bool line_attached,detach_pending,line_pending;
    uint32_t line_delivery;                 /* the host delivery its line's pending accounting carries */
    unsigned upper;                         /* its index in upper.h member[] */
    bool connected;                         /* its MiniportISR is on the chain (masked otherwise) */
    bool live;
    /* fx-ndis round 33 (decision 4): the member's own installed package
     * (retained by its installed record for the host's lifetime): its INF's
     * "adapter/" defaults (view 5), its NdisOpenFile files, its written
     * values' record (NDIS_CONFIG_PART_MEMBER). NULL: the host's package. */
    const struct ndp_manifest *parameters;
};
/* The F6 network promise (docs/design/ndis-admission.md): every MM_NET page,
 * the lwIP region included, stays within 1024 pages (4 MiB). The driver host's
 * expansion pool and its bookkeeping are charged against it page by page. */
#define NDIS_NET_BUDGET_PAGES 1024u
/* MM_NET pages resident now (every zone). */
uint32_t ndis_net_resident_pages(void);
/* The NT pool's expansion window, NDIS_NT_POOL_WINDOW_LIMIT bytes from here
 * (above the runtime, below BAR views at 0x80000000). */
#define NDIS_NT_POOL_WINDOW_OFFSET 0x04000000u
/* The runtime area's fixed part (native.c ndis_native_prepare): the
 * dispatcher (256 bytes) and the NT then NDIS veneers to NDIS_VENEER_END,
 * the read-only KeTickCount page, then the dispatch stacks, the shared
 * channel and the pool. Size the veneer pages from the actual service
 * tables. The same per-host reservation pays for them; adding a service
 * never enlarges that reservation or leaves an executable page writable. */
#define NDIS_VENEER_END ((256u+(NDIS_NT_EXPORTS+NDIS_SERVICE_COUNT)*32u+4095u)&~4095u)
#define NDIS_TICK_PAGE NDIS_VENEER_END
#define NDIS_RUNTIME_FIXED (NDIS_TICK_PAGE+4096u)
/* fx-ndis round 25 (lead decision 3): one dispatch stack per callback depth
 * (NDIS_HOST_DEPTH of them, below the runtime's fixed part), each
 * KERNEL_STACK_SIZE bytes, the x86 NT kernel stack a driver routine runs on
 * (12,288: ReactOS 0.4.15 sdk/include/xdk/x86/ke.h; the WDK's wdm.h). The
 * exception data (CONTEXT, EXCEPTION_RECORD, EXCEPTION_POINTERS) goes on the
 * faulting stack as KiDispatchException puts it on the NT kernel stack, so a
 * driver that stays within the stack Windows gives it leaves room for it. */
#define NDIS_DISPATCH_STACK_BYTES 12288u
#define NDIS_DISPATCH_STACKS (NDIS_HOST_DEPTH*NDIS_DISPATCH_STACK_BYTES)
/* Kernel-owned resources measured at enumeration, never binary evidence. */
struct ndis_hardware {
    const char *name;
    uint16_t vendor,device,sub_vendor,sub_device;
    uint8_t revision;
    bool shared_mask;
    uint32_t bar_bytes[6]; /* extents measured by the PCI registry */
    uint32_t config_write[8]; /* owned device-specific config bytes only */
    bool (*mask)(struct ndis_native *,bool);
    int (*cause)(struct ndis_native *);
    bool (*stop)(struct ndis_native *);
};
/* Non-PCI grants are exact Configuration Manager ranges, never PCI BARs. */
bool ndis_native_isa_setup(struct ndis_native *);
bool ndis_native_isa_range(const struct ndis_native *,unsigned type,uint32_t base,uint32_t bytes);
const struct ndis_hardware *ndis_hardware_resources(const struct ntimage *,const struct pci_func *);
/* After the host/member's mappings, task and resource claims are retired. */
void ndis_hardware_retire(const struct pci_func *,const struct ndis_hardware *);
bool ndis_qualified_package(const uint8_t hash[32],const struct pci_func *,const uint8_t seal[32]);
bool ndis_package_busy(const struct pci_func *);
struct ndis_pccard;
struct ndis_native {
    struct ndis_system_vm_native *system_vm;
    struct ndis_pccard *pccard; /* exact socket insertion; nonpci is a bus distinction, never an ISA enumerator substitute */
    struct ndis_fullmac_native *fullmac;
    struct ndis_user_host host;
    struct ndis_user_memory memory;
    struct ndis_channel channel;
    struct task *task;
    struct pci_func pci;
    bool nonpci;
    bool isa_bus_master_used;       /* cascade grant used: masking alone cannot prove device idle */
    bool system_shutdown_issued,system_shutdown_complete;
    struct ndis_isa_identity isa_id;
    struct ndis_cm_assignment isa;
    struct ndis_isa_claims isa_claims;
    struct ndis_isa_restore_guard *isa_restore_guard;
    struct ndis_hardware isa_hardware;
    const struct ndis_hardware *hardware;
    const char *owner;
    int irq_claim;
    int port_claim[48];gen_t port_generation[48];
    unsigned port_count;
    gen_t irq_generation;
    /* isr/dpc: a MiniportISR registration made before ndis_native_bind
     * (connected at bind); the live routines are the chain below. */
    uint32_t isr, dpc, irq_delivery, isr_callback,dpc_callback;
    uint32_t shared_address,adapter_context,callback_token[NDIS_RING_SLOTS];
    uint32_t result_token[NDIS_RING_SLOTS],result[NDIS_RING_SLOTS];
    /* PCCARD's 0:32 callback ABI (Intel US5696970): kernel-owned registers,
     * never an NT argument vector supplied by the foreign driver. */
    struct ndis_register_callback { uint32_t eax,ebx,ecx,edx,esi,edi,ebp; } callback_registers[NDIS_RING_SLOTS];
    bool register_callback[NDIS_RING_SLOTS];
    bool irq_attached,detach_pending,retained,irq_accounted,dpc_phase,orderly_waiting_drain;
    uint16_t isa_irq_attached,isa_irq_pending,isa_irq_detach;
    uint8_t isa_irq_active;
    /* fx-ndis round 24 (lead decision 2): the routines connected to the
     * host's line, chained as Windows chains interrupt objects on one vector
     * (ReactOS 0.4.15 ntoskrnl/ke/i386/irqobj.c KeConnectInterrupt,
     * KiChainedDispatch): in connection order; NDIS MiniportISR entries
     * (isr(&recognized, &queue_dpc, context), then dpc(context)) and
     * IoConnectInterrupt KSERVICE_ROUTINEs (isr(object, context), BOOLEAN in
     * AL, no DPC phase: the routine queues its own KDPC). A delivery walks
     * isr_at: level-sensitive stops at the first routine that recognises it;
     * latched walks every routine and passes again while one recognised
     * (isr_pass). Recognising routines that asked for a DPC (dpc_owed, bit
     * per entry) run their DPCs in order before the line is rearmed. */
    struct ndis_native_isr { uint32_t isr,dpc,context,object;bool live,service,shared,latched,fullmac;uint8_t line,dirql; } isrs[NDIS_NATIVE_ISRS];
    uint8_t isr_at,dpc_owed;bool isr_any,isr_pass;
    /* fx-ndis round 32 (teams): the other adapters of the group (installed
     * before ndis_native_bind, claims and grants already in the host's
     * port and memory records). */
    struct ndis_native_member member[NDIS_TEAM_MEMBERS-1];
    unsigned member_count;
    bool bringup_passed;
    struct ndis_activation *packet_admission; /* installed worker; raw full-MAC protocol traffic */
    struct ndis_irda irda; /* own LAP identity/connectionless receive queue */
    void *worker_context;
    void (*wake_worker)(void *);
    void (*complete_tx)(void *,uint32_t,int);
    struct mm_pin runtime_pin;
    uint32_t runtime_physical,runtime_bytes,runtime_base,runtime_mapped;
    struct ndis_user_export nt_exports[NDIS_NT_EXPORTS+NDIS_SERVICE_COUNT];
    struct ndis_nt_runtime nt;
    struct ndis_nt_services services;
    struct kwait nt_wait;
    /* Last AC line state delivered to \\Callback\\PowerState (PO_CB_AC_STATUS). */
    bool ac_known,ac_online;
    bool clock_known; uint32_t clock_generation; /* \Callback\SetSystemTime producer */
    struct ndis_miniport miniport;
    struct ndis_services ndis;
    /* fx-ndis round 29: the protocol / IM binding engine of this host
     * (binding.h). Round 30: the physical miniport is its adapter 0 once it
     * runs, and IM instances run as virtual miniports (upper.h); the netif
     * follows the first running virtual miniport. */
    struct ndis_binding binding;
    struct ndis_upper upper;
    struct netif *netif;
    uint32_t net_token[NDIS_RING_SLOTS];uint16_t net_length[NDIS_RING_SLOTS];
    /* fx-ndis round 20: NdisWriteConfiguration values (native_ndis.c), kept
     * for the adapter's boot lifetime across host restarts. */
    struct ndis_config_write *config_writes;
    uint32_t config_write_bytes;
    /* fx-ndis round 24: volatile keys (boot lifetime, charged to the bytes above). */
    struct ndis_config_volatile *config_volatile;
    /* fx-ndis round 24: the export drivers of this host, dependencies first. */
    struct ndis_native_module *modules[NDIS_HOST_MODULES];
    unsigned module_count;
    struct ndis_module_set module_set;
    /* fx-ndis round 25: the driver's unload (ndis_native_unload). The
     * import graph between the host's images and each export driver's
     * DllUnload are recorded when the images load; the rest is the unload's
     * progress (phase, the routine running, its token and deadline). */
    struct ndis_unload_walk unload_walk;
    uint32_t module_unload[NDIS_HOST_MODULES];
    uint32_t unload_token,unload_routine;uint64_t unload_due;uint8_t unload_phase;
    uint8_t unload_component;              /* round 31: the next component whose unload handler runs */
    /* fx-ndis round 32 (lead decision 4): within a driver's unload, the
     * ProtocolUnload routines of its protocols first (unload_list, taken
     * once its bindings are gone), then its DriverUnload; unload_step is
     * the position in that list. */
    uint8_t unload_step,unload_count;
    bool unload_waiting;                   /* its bindings are still going (bounded) */
    uint32_t unload_list[NDIS_BIND_PROTOCOLS];
    /* fx-ndis round 32 (hot binding): each component's image in modules[]
     * (-1: none; installed.c sets it when the image loads), and the removal
     * of one component from the running host (ndis_native_component_remove). */
    int8_t component_module[NDIS_BIND_PROTOCOLS];
    struct ndis_native_hot {
        uint8_t phase,component,step,count,kind;
        uint32_t list[NDIS_BIND_PROTOCOLS];
        uint32_t token,routine;
        uint64_t due,deadline;
        bool walked[NDIS_HOST_MODULES];      /* modules this removal's walk unloaded */
    } hot;
    /* fx-ndis round 32 (agent G, round-32 decision 2 of agent B): a component
     * driver that left the running host while device objects of its
     * DRIVER_OBJECT remain keeps its image, as Windows keeps a driver image
     * until the driver object's last reference (each device object holds
     * one): held[] records the image's module slot, the driver object and a
     * DriverUnload still owed (unload: deferred while one of its devices was
     * referenced or had a device attached, ReactOS IopUnloadDriver);
     * held_release is the release in progress (ndis_native_held_poll). */
    struct ndis_native_held { uint32_t driver,unload;int8_t module;bool live,logged; } held[NDIS_BIND_PROTOCOLS];
    struct { uint8_t phase,entry,kind;uint32_t token,routine;uint64_t due;bool walked[NDIS_HOST_MODULES]; } held_release;
    /* fx-ndis round 32 (agent G): the host's system-DMA channels (sysdma.h)
     * and the pins of their map buffers (sysdma_kernel.c). */
    struct ndis_sysdma sysdma;
    struct mm_pin sysdma_pin[NDIS_SYSDMA_CHANNELS];
    /* fx-ndis round 26 (lead decision 3): the bus package's PnP sequence
     * when this host holds a WDM bus driver below the miniport (owned by the
     * installed adapter); the unload removes the bus after the miniport's
     * own unload, then calls the bus driver's DriverUnload. */
    struct ndis_bus_host *bus_host;
    /* fx-ndis round 21 (lead decision 1): the values persist in the
     * package's sealed SYSTEM-store record (config_store.h). sequence counts
     * successful writes (loaded from the record), persisted the sequence
     * last made durable; the installed worker stores newer ones. */
    uint32_t config_sequence,config_persisted;
    /* fx-ndis round 28 (lead decision 5): the bus driver's own written
     * values ("bus/" keys, its service-key view below a child) persist in
     * the bus package's record, with their own sequence. */
    uint32_t config_bus_sequence,config_bus_persisted;
    /* fx-ndis round 31 (lead decision 5): each component protocol's written
     * values ("#<c>/" keys: its per-binding keys, its service key, its
     * virtual instances' keys) persist in that protocol package's own record. */
    uint32_t config_component_sequence[NDIS_BIND_PROTOCOLS],config_component_persisted[NDIS_BIND_PROTOCOLS];
    /* fx-ndis round 33 (lead decision 4b): each team member's written
     * values ("@<bus>:<dev>.<fn>/" keys: its own driver key) persist in its
     * own package's record, with their own sequences. */
    uint32_t config_member_sequence[NDIS_TEAM_MEMBERS-1],config_member_persisted[NDIS_TEAM_MEMBERS-1];
    /* Round 33 (decision 4a): the next other driver whose unload handler
     * the orderly unload runs (upper.h driver[]). */
    uint8_t unload_driver;
};
/* n and its metadata have boot-pinned lifetime (never stack storage). Caller
 * reserves all image, payload, stacks, rings and metadata in F6 budget,
 * installs typed grants and supplies a blocked raw user task. No native owner
 * may still be attached. Validates the installed package before hardware access. */
int ndis_native_bind(struct ndis_native *,struct task *,struct ntimage *,unsigned pci_index,
                      int irq_claim,gen_t,const char *owner,uint32_t generation,
                      uint32_t dispatcher,uint32_t stack_top,uint32_t stack_bytes,
                      struct ndis_channel_shared *,bool shared);
/* Native top half and worker-side drain; foreign callbacks never run here. */
void ndis_native_poll(struct ndis_native *);
void ndis_native_tick(struct ndis_native *);
int ndis_native_enqueue(struct ndis_native *,enum ndis_host_kind,uint32_t address,
                         unsigned argc,const uint32_t *arguments,uint64_t now,uint32_t *token);
int ndis_native_enqueue_registers(struct ndis_native *,uint32_t address,
                                  const struct ndis_register_callback *,uint64_t now,uint32_t *token);
/* NDIS MiniportISR registration (context n->adapter_context), shared and
 * level-sensitive as ndis_mp_irq admits it, and its removal. */
int ndis_native_irq_bind(struct ndis_native *,uint32_t isr,uint32_t dpc);
int ndis_native_irq_unbind(struct ndis_native *);
/* fx-ndis round 24: connect a routine to the chain (KeConnectInterrupt's
 * rule: a second routine only when every connected one and the new one
 * share the vector in the same mode), or disconnect the entry whose
 * service object (KSERVICE) or isr (NDIS, object 0) matches. Disconnection
 * needs no delivery in progress; the last one detaches the line. */
int ndis_native_irq_connect(struct ndis_native *,const struct ndis_native_isr *);
int ndis_native_irq_disconnect(struct ndis_native *,bool service,uint32_t key);
int ndis_native_miniport_init(struct ndis_native *);
int ndis_native_stop(struct ndis_native *,const char *reason);
/* A different card at a retired PCI address has a different registry key.
 * Caller persists the previous package's values before forgetting them. */
int ndis_native_config_forget(struct ndis_native *);
int ndis_native_take_result(struct ndis_native *,uint32_t generation,uint32_t token,uint32_t *result);
/* fx-ndis round 23: the written-value store (native_ndis.c) for the NT
 * registry services, and the IoConnectInterrupt binding (native.c). */
uint32_t ndis_native_config_write(void *,const char *key,const char *name,uint32_t type,uint32_t bytes,
                                  int (*fill)(void *,uint8_t *,uint32_t),void *fill_context);
int ndis_native_config_value(void *,unsigned index,struct ndp_value_view *out);
/* fx-ndis round 24: volatile keys (nt_services.h config_key's operations). */
int ndis_native_config_key(void *,const char *key,unsigned op);
/* \\Callback\\PowerState producer (task context, bounded): every live host's
 * registrations are called with (PO_CB_SYSTEM_STATE_LOCK, entering_s0) before
 * CiukiOS leaves S0 (standby, shutdown, restart) and after it re-enters S0. */
void ndis_power_state_change(bool entering_s0);
/* Bounded/idempotent terminal power-off/restart notification. Standby uses
 * only PowerState; it must never invoke adapter Shutdown handlers. */
void ndis_native_system_shutdown(void);
unsigned ndis_native_pci_read(struct ndis_native *,unsigned offset,void *,unsigned bytes);
unsigned ndis_native_pci_write(struct ndis_native *,unsigned offset,const void *,unsigned bytes);
/* Function-local command/status operations with verified write readback. */
bool ndis_native_pci_intx_mask(struct ndis_native *,bool masked);
bool ndis_native_pci_decode(struct ndis_native *,bool master);
/* Converted full-MAC common memory is pinned before enabling its owned
 * PCI function. It has no miniport map-register/attribute surrogate. */
bool ndis_native_fullmac_decode(struct ndis_native *);
int ndis_native_pci_intx_cause(struct ndis_native *);
bool ndis_native_no_idle_proof(struct ndis_native *);
bool ndis_native_e100_mask(struct ndis_native *,bool masked);
int ndis_native_e100_cause(struct ndis_native *);
int ndis_native_isr_result(struct ndis_native *,uint32_t generation,uint32_t delivery,
                            bool recognized,bool queue_dpc,uint64_t now);
void ndis_native_callback_result(struct ndis_native *,const struct ndis_host_event *,uint32_t result);
/* Bounded resident payload copy; uses the same original live ledger pin. */
int ndis_native_prepare(struct ndis_native *,struct ntimage *,const void *file,uint32_t bytes,
                         const char *name,uint32_t generation,uint32_t reserved_bytes,
                         uint32_t image_base,uint32_t runtime_base,
                         const struct ndis_native_module_source *modules,unsigned module_count);
/* fx-ndis round 24: every image of the host (the driver's and its export
 * drivers') kept as quarantine keeps it. */
void ndis_native_retain_memory(struct ndis_native *);
/* Pre-entry rollback only; quarantined/entered memory is retained. */
int ndis_native_discard(struct ndis_native *);
int ndis_native_init_hold(struct ndis_native *,bool acquire);
/* fx-ndis round 25: the orderly unload of the host's images after
 * MiniportHalt, as Windows unloads an NDIS miniport driver once its last
 * adapter is halted (ReactOS 0.4.15 ntoskrnl/io/iomgr/driver.c
 * IopUnloadDriver: DriverUnload, then MmUnloadSystemImage; NDIS calls the
 * handler NdisMRegisterUnloadHandler registered, ReactOS 0.4.15
 * drivers/network/ndis/ndis/miniport.c; Microsoft's NdisMRegisterUnloadHandler
 * page: it runs after the miniport instances are halted). First the
 * registered unload handler with the DRIVER_OBJECT, then the export drivers'
 * DllUnload in MiDereferenceImports order (ntimage.h ndis_unload_walk); each
 * routine runs in the host at PASSIVE_LEVEL and must return within
 * NDIS_UNLOAD_BOUND_US. Polled: -EAGAIN while a routine runs; 0 when done
 * (also when the miniport stopped through its shutdown handler: Windows
 * does not unload drivers at power-off); -EIO when the host is not live or
 * a routine hung or could not be queued (the host is stopped as a fault,
 * with its attempt record). A DllUnload failure status keeps that module
 * loaded, as Windows does, and is not a fault; the host's address space goes
 * with the host afterwards in every case. Round 26: with a bus driver
 * (bus_host), the miniport leaves the child's stack and the bus is removed
 * (bus.h ndis_bus_host_remove), DriverUnload last; a vetoed removal ends the
 * unload (the host still stops: the device goes with it). */
#define NDIS_UNLOAD_BOUND_US 2000000u
int ndis_native_unload(struct ndis_native *,uint64_t now);
int ndis_native_miniport_start(struct ndis_native *,uint32_t driver,uint32_t path);
/* fx-ndis round 32 (teams, round 31 lead decision 1): a team member's
 * function joins the host before ndis_native_bind (its port ranges and
 * memory BAR grants are added to the host's records by the caller, with
 * claims owned by the host's owner; irq_claim is its line's claim, the
 * host's own when the lines are the same). ndis_native_bind validates them
 * against the members' functions too. 1 joined. */
int ndis_native_member_join(struct ndis_native *,const struct pci_func *,int irq_claim,gen_t irq_generation);
/* After ndis_native_miniport_init: each member's miniport block is
 * registered with the upper edge (its name "\Device\{GUID}" from its
 * function, as the first adapter's), started after the first adapter runs. */
int ndis_native_members_attach(struct ndis_native *);
/* Bus mastering on the member function m (the services' dma_enable). */
bool ndis_native_member_decode(struct ndis_native *,const struct ndis_miniport *);
/* The member's MiniportISR (NdisMRegisterInterrupt with its adapter
 * handle) connected or disconnected (context: its MiniportAdapterContext),
 * and its configuration space under the host's rules. */
int ndis_native_member_irq(struct ndis_native *,struct ndis_native_member *,bool install,uint32_t isr,uint32_t dpc,uint32_t context);
unsigned ndis_native_member_pci(struct ndis_native *,const struct ndis_native_member *,bool write,unsigned offset,void *,unsigned bytes);
/* Member k's miniport (NULL before its start), and Disable/Enable of it. */
struct ndis_miniport *ndis_native_member_miniport(struct ndis_native *,unsigned k);
int ndis_native_member_disable(struct ndis_native *,unsigned k,bool disabled);
/* The host's stop: every member halted first (true once none runs). */
bool ndis_native_members_halted(struct ndis_native *);
/* fx-ndis round 32 (agent H): Disable (true) / Enable (false) of the host's
 * first adapter alone while team members run (upper.h
 * ndis_upper_first_disable); 1 done or queued. And whether the first adapter
 * feeds the host's netif (no virtual miniport runs above it). */
int ndis_native_first_disable(struct ndis_native *,bool disabled);
bool ndis_native_first_feeds(struct ndis_native *);
/* The "\Device\{GUID}" name the host gives function p's adapter (the same
 * as package.c ndp_adapter_guid). */
void ndis_native_device_name(const struct ndis_native *,char out[NDIS_BIND_NAME]);
void ndis_native_adapter_name(const struct pci_func *,char out[80]);
/* fx-ndis round 32 (agent H): a team member's instance tag "@<bus>:<dev>.<fn>"
 * (lowercase hex): its written adapter values are kept under
 * "<tag>/adapter/<path>" in the host's store; round 33 (decision 4b): they
 * persist in the member's own package's record (NDIS_CONFIG_PART_MEMBER). */
void ndis_native_member_tag(const struct pci_func *,char out[16]);
/* fx-ndis round 33 (decision 4): member k's own installed package (its
 * view-5 INF defaults, its NdisOpenFile files; parameters above) and its
 * NdisMQueryAdapterInstanceName string (host pool; 0: the host's), set
 * after ndis_native_bind and before the member starts. 1 done. */
int ndis_native_member_package(struct ndis_native *,unsigned k,const struct ndp_manifest *,uint32_t instance_string);
/* fx-ndis round 33 (lead decision 4a, mixed-driver teams): member k is an
 * adapter of another miniport driver image loaded into the host as a module
 * (entry: its DriverEntry; driver_object and registry_path made for it as the
 * I/O manager makes them). Members naming the same entry share that driver
 * (one DriverEntry, one NdisMRegisterMiniport). Its DriverEntry runs when its
 * first member's turn comes, after the host's first adapter runs (upper.h
 * driver[]). After ndis_native_bind, before the member starts. 1 done. */
int ndis_native_member_driver(struct ndis_native *,unsigned k,uint32_t entry,uint32_t driver_object,uint32_t registry_path);
/* Member k's problem from its driver ("team_member_driver_entry_failed":
 * that driver's DriverEntry failed or registered no miniport, Windows'
 * CM_PROB_FAILED_DRIVER_ENTRY), or NULL. */
const char *ndis_native_member_problem(struct ndis_native *,unsigned k);
/* fx-ndis round 33 (lead, agent C): a member driver whose DriverEntry
 * returned a failure status leaves the host as Windows unloads it (no
 * DriverUnload; its image released under the held-image rules,
 * ndis_native_held_poll); its members keep code 37. From ndis_native_poll. */
void ndis_native_member_drivers_poll(struct ndis_native *);
/* fx-ndis round 32 (hot binding): images loaded into a running host, as
 * Windows loads a protocol driver whose service starts while adapters run
 * (ReactOS 0.4.15 ntoskrnl/io/iomgr/driver.c IopLoadDriver ->
 * MmLoadSystemImage, which loads the image and the export drivers it needs
 * into the one kernel address space). The host must be quiescent (its task
 * blocked between calls). Each source goes to a free module slot (a slot a
 * removal emptied, else the next one; NDIS_HOST_MODULES-1 at most), at that
 * slot's execution base, against the modules already loaded and the host's
 * export table, with its own flag table; its pages come from what the host's
 * reservation still holds, at most budget bytes more. index[i] receives the
 * slot of sources[i]. 1 when every source loaded; 0 when one did not (the
 * ones loaded by this call are unloaded again: nothing changes). The new
 * export drivers' DllInitialize is the caller's (installed.c), as at start.
 *
 * ndis_native_module_unload: MmUnloadSystemImage of slot index: its pages
 * revoked and freed, its reservation returned, the slot emptied (module set,
 * unload graph, DllUnload routine). Only an image no loaded image imports;
 * the host must be quiescent. 1 done, 0 refused. */
int ndis_native_modules_load(struct ndis_native *,const struct ndis_native_module_source *,unsigned count,uint32_t budget,
                             unsigned *index);
/* The host's task is blocked between two calls (images may change). */
bool ndis_native_quiescent(struct ndis_native *);
int ndis_native_module_unload(struct ndis_native *,unsigned index);
/* fx-ndis round 32 (hot binding): component c leaves the running host, as
 * NetCfg removes a protocol or intermediate driver on Windows 2000/XP
 * without a restart: ProtocolUnbindAdapter for each of its bindings and its
 * virtual miniports halted (binding.h ndis_bind_owner_release; a binding
 * that does not go within NDIS_BIND_PENDING_US+NDIS_BIND_CALL_US stops the
 * host as "component-unbind-hang"), ProtocolUnload of each protocol it
 * registered (decision 4), its DriverUnload (the NdisMRegisterUnloadHandler
 * routine, else DRIVER_OBJECT->DriverUnload) with its DRIVER_OBJECT, its
 * leftover registrations dropped, the DllUnload walk from its image
 * (MiDereferenceImports), then its image and the export drivers that walk
 * unloaded leave the address space. Each routine is bounded by
 * NDIS_UNLOAD_BOUND_US (a hang stops the host as a fault). A component whose
 * DriverEntry never succeeded only has its image unloaded. Polled from the
 * installed worker with the host's own polling: -EAGAIN in progress, 0 done
 * (n->ndis.component[c] cleared, component_module[c] -1), -EIO when the host
 * stopped. */
int ndis_native_component_remove(struct ndis_native *,unsigned c,uint64_t now);
/* fx-ndis round 32 (agent G): the held images (held[] above). A component
 * removal whose driver still has device objects ends with the component
 * slot free and its image held; a DriverUnload deferred by a referenced
 * device is called once none of its devices is referenced or has a device
 * attached (WRK/ReactOS IopUnloadDevice's automatic unload); once the
 * driver has no device object left, its image is released as
 * MmUnloadSystemImage releases it (the DllUnload walk from it, then its
 * pages and the ones the walk unloaded) and the DRIVER_OBJECT leaves the
 * host's drivers. An image (or one the walk unloads) that a timer, DPC,
 * work item, callback or PnP registration still names is not unloaded: the
 * host stops as "driver-unloaded-pending-operations" (Windows' bug checks
 * 0xC7/0xCE, contained). Polled from ndis_native_poll: -EAGAIN while a
 * release is in progress, 0 idle, -EIO when the host stopped. Each routine
 * is bounded by NDIS_UNLOAD_BOUND_US. held_busy: a release is in progress
 * (component removals and the driver's unload wait for it). */
int ndis_native_held_poll(struct ndis_native *,uint64_t now);
bool ndis_native_held_busy(const struct ndis_native *);
/* fx-ndis round 33 (agent B, decision 3c): a WDM child-bus driver that left
 * its devnodes in place (bus.h ndis_bus_host_driver_remove) unloads as a
 * held component's driver does: its DriverUnload (unload, from
 * DRIVER_OBJECT+0x34) once none of its devices is referenced, then its image
 * (module, its slot) after its last device object (the DllUnload walk from
 * it, MmUnloadSystemImage). A driver without a DriverUnload is not given
 * here: it stays loaded (ReactOS IopUnloadDriver refuses it) until the host
 * stops. 1 recorded, 0 refused (no unload routine, table full).
 * ndis_native_driver_held: 0 its record is gone (unloaded), 1 its
 * DriverUnload is owed or its release runs, 2 its image is kept by device
 * objects it left. */
int ndis_native_driver_release(struct ndis_native *,uint32_t driver,uint32_t unload,int module);
int ndis_native_driver_held(struct ndis_native *,uint32_t driver);
/* fx-ndis round 32: component c's written values ("#<c>/" keys) leave the
 * host's store once its removal persisted them (the slot's next protocol
 * starts from its own record); the part's sequences restart at 0. */
void ndis_native_config_part_clear(struct ndis_native *,unsigned part);
/* Move a durable stopped member's tagged values/volatile keys to its own
 * stopped/new context before the group's member mapping changes. */
int ndis_native_config_member_split(struct ndis_native *,unsigned member,struct ndis_native *);
/* fx-ndis round 25: the host operations a bus-driver PnP model (bus.h)
 * runs on: driver routines as PASSIVE lifecycle calls, their results, the
 * host's liveness, and a fault stop with the attempt record. */
struct ndis_bus_ops;
void ndis_native_bus_ops(struct ndis_native *,struct ndis_bus_ops *);
/* fx-ndis round 21: the written values as a sealed record bound to the
 * package seal (out[cap], *bytes), and a record read back at host start
 * (before MiniportInitialize; a value written this boot is kept). Both 0
 * on failure; a record that fails validation changes nothing (out of
 * memory part-way keeps the values restored so far, each whole). */
int ndis_native_config_record(struct ndis_native *,const uint8_t seal[32],uint8_t *out,size_t cap,size_t *bytes);
int ndis_native_config_restore(struct ndis_native *,const uint8_t seal[32],const uint8_t *record,size_t bytes);
/* fx-ndis round 28 (lead decision 5): the record of one package of the host.
 * NDIS_CONFIG_PART_OWN: the host's package (every durable value but the bus
 * driver's "bus/" ones, which a round-27 child record may still carry and
 * restore reads as they are); NDIS_CONFIG_PART_BUS: the bus package's own
 * record when a child is bound: its "bus/<path>" values stored as
 * "service/<path>", the keys its record has when the bus runs alone, and
 * read back the same way ("service/" entries only). */
#define NDIS_CONFIG_PART_OWN 0u
#define NDIS_CONFIG_PART_BUS 1u
/* fx-ndis round 31 (lead decision 5): component protocol c's own record
 * (ndis_services.h component[c].protocol): its "#<c>/<view>/<path>" values
 * stored as "<view>/<path>" ("binding/<adapter>...", "service/...",
 * "instance/{GUID}..."), the protocol's own private views, as Windows keeps
 * them under the protocol's service key. Restoring the host's own record
 * moves a round-30 record's "protsvc/" values and, with a separate
 * protocol package, its "binding/" values to component 0's record. */
#define NDIS_CONFIG_PART_COMPONENT(c) (2u+(c))
/* fx-ndis round 33 (lead decision 4b): per-device settings records are the
 * rule, as Windows keeps one driver key per adapter instance
 * (Class\{4D36E972-E325-11CE-BFC1-08002BE10318}\NNNN): team member k's
 * written values ("@<bus>:<dev>.<fn>/<view>/<path>" keys) are its own
 * package's record, stored without the tag ("<view>/<path>", the keys a
 * host of that device alone uses) and read back with it. Restoring the
 * host's own record moves a round-32 record's "@<tag>/" entries: a member's
 * to that member's record, the host's own function's to its unprefixed
 * keys; a tag of a function not in the host stays as it is. */
#define NDIS_CONFIG_PART_MEMBER(k) (2u+NDIS_BIND_PROTOCOLS+(k))
#define NDIS_CONFIG_PARTS (2u+NDIS_BIND_PROTOCOLS+NDIS_TEAM_MEMBERS-1u)
int ndis_native_config_record_part(struct ndis_native *,unsigned part,const uint8_t seal[32],uint8_t *out,size_t cap,size_t *bytes);
int ndis_native_config_restore_part(struct ndis_native *,unsigned part,const uint8_t seal[32],const uint8_t *record,size_t bytes);
/* fx-ndis round 31: a part's current (persisted false) or persisted sequence,
 * and recording a part made durable at sequence. */
uint32_t ndis_native_config_part_sequence(struct ndis_native *,unsigned part,bool persisted);
/* fx-ndis round 31 (lead decision 2): the installed protocol packages that
 * bind adapter (package_kernel.c), in package-name order, at most cap
 * (bounded by NDIS_BIND_PROTOCOLS), each with its virtual-miniport package
 * (NULL none) and the installed path of its image; the count. The caller
 * releases each record (ndis_package_release). */
struct ndis_protocol_package { struct ndp_manifest *protocol,*virtual_package; char path[240]; };
unsigned ndis_package_protocols_for(const struct ndp_manifest *adapter,struct ndis_protocol_package *out,unsigned cap);
void ndis_native_config_part_persisted(struct ndis_native *,unsigned part,uint32_t sequence);
#endif
