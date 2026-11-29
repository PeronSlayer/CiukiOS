/* Trusted adapter/task integration. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_NATIVE_H
#define CIUKI_NDIS_NATIVE_H
#include "userhost_kernel.h"
#include "user_memory.h"
#include "channel.h"
#include "nt_services.h"
#include "ndis_services.h"
struct ndis_native;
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
 * channel and the pool. fx-ndis round 21 (lead decision 4): one more veneer
 * page (three, from two) for the NT exports this round adds and the NDIS
 * intermediate/protocol entry points. */
#define NDIS_VENEER_END 12288u
#define NDIS_TICK_PAGE NDIS_VENEER_END
#define NDIS_RUNTIME_FIXED (NDIS_TICK_PAGE+4096u)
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
const struct ndis_hardware *ndis_hardware_resources(const struct ntimage *,const struct pci_func *);
bool ndis_qualified_package(const uint8_t hash[32],const struct pci_func *,const uint8_t seal[32]);
bool ndis_package_busy(const struct pci_func *);
struct ndis_native {
    struct ndis_user_host host;
    struct ndis_user_memory memory;
    struct ndis_channel channel;
    struct task *task;
    struct pci_func pci;
    const struct ndis_hardware *hardware;
    const char *owner;
    int irq_claim;
    int port_claim[6];gen_t port_generation[6];
    unsigned port_count;
    gen_t irq_generation;
    uint32_t isr, dpc, irq_delivery, isr_callback,dpc_callback;
    uint32_t shared_address,adapter_context,callback_token[NDIS_RING_SLOTS];
    uint32_t result_token[NDIS_RING_SLOTS],result[NDIS_RING_SLOTS];
    bool irq_attached,detach_pending,retained,irq_accounted,dpc_phase;
    /* fx-ndis round 23: the line is bound to an IoConnectInterrupt
     * KSERVICE_ROUTINE: isr is Routine(service_object, adapter_context), its
     * BOOLEAN result the recognition; no DPC phase (the routine queues its
     * own KDPC). */
    bool service_isr;uint32_t service_object;
    bool bringup_passed;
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
    struct netif *netif;
    uint32_t net_token[NDIS_RING_SLOTS];uint16_t net_length[NDIS_RING_SLOTS];
    /* fx-ndis round 20: NdisWriteConfiguration values (native_ndis.c), kept
     * for the adapter's boot lifetime across host restarts. */
    struct ndis_config_write *config_writes;
    uint32_t config_write_bytes;
    /* fx-ndis round 21 (lead decision 1): the values persist in the
     * package's sealed SYSTEM-store record (config_store.h). sequence counts
     * successful writes (loaded from the record), persisted the sequence
     * last made durable; the installed worker stores newer ones. */
    uint32_t config_sequence,config_persisted;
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
int ndis_native_irq_bind(struct ndis_native *,uint32_t isr,uint32_t dpc);
int ndis_native_irq_unbind(struct ndis_native *);
int ndis_native_miniport_init(struct ndis_native *);
int ndis_native_take_result(struct ndis_native *,uint32_t generation,uint32_t token,uint32_t *result);
/* fx-ndis round 23: the written-value store (native_ndis.c) for the NT
 * registry services, and the IoConnectInterrupt binding (native.c). */
uint32_t ndis_native_config_write(void *,const char *key,const char *name,uint32_t type,uint32_t bytes,
                                  int (*fill)(void *,uint8_t *,uint32_t),void *fill_context);
int ndis_native_config_value(void *,unsigned index,struct ndp_value_view *out);
/* \\Callback\\PowerState producer (task context, bounded): every live host's
 * registrations are called with (PO_CB_SYSTEM_STATE_LOCK, entering_s0) before
 * CiukiOS leaves S0 (standby, shutdown, restart) and after it re-enters S0. */
void ndis_power_state_change(bool entering_s0);
unsigned ndis_native_pci_read(struct ndis_native *,unsigned offset,void *,unsigned bytes);
unsigned ndis_native_pci_write(struct ndis_native *,unsigned offset,const void *,unsigned bytes);
/* Function-local command/status operations with verified write readback. */
bool ndis_native_pci_intx_mask(struct ndis_native *,bool masked);
bool ndis_native_pci_decode(struct ndis_native *,bool master);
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
                         uint32_t image_base,uint32_t runtime_base);
/* Pre-entry rollback only; quarantined/entered memory is retained. */
int ndis_native_discard(struct ndis_native *);
int ndis_native_init_hold(struct ndis_native *,bool acquire);
int ndis_native_miniport_start(struct ndis_native *,uint32_t driver,uint32_t path);
/* fx-ndis round 21: the written values as a sealed record bound to the
 * package seal (out[cap], *bytes), and a record read back at host start
 * (before MiniportInitialize; a value written this boot is kept). Both 0
 * on failure; a record that fails validation changes nothing (out of
 * memory part-way keeps the values restored so far, each whole). */
int ndis_native_config_record(struct ndis_native *,const uint8_t seal[32],uint8_t *out,size_t cap,size_t *bytes);
int ndis_native_config_restore(struct ndis_native *,const uint8_t seal[32],const uint8_t *record,size_t bytes);
#endif
