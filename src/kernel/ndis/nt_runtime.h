/* Per-adapter NT5 service state; all ownership is kernel-private.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_NT_RUNTIME_H
#define CIUKI_NDIS_NT_RUNTIME_H
#include "userhost.h"
#include <ciuki/ledger.h>
#define NDIS_NT_OBJECTS 32u
/* Pool bookkeeping: the initial record and run storage; both grow through
 * ops.store (Windows' nonpaged pool has no allocation-count bound). */
#define NDIS_NT_ALLOCS 128u
#define NDIS_NT_RUNS 8u
/* Expansion window of the pool (Windows' expansion nonpaged pool): at most
 * the host's whole quota, the F6 network ceiling (NDIS_IMAGE_LIMIT). */
#define NDIS_NT_POOL_WINDOW_LIMIT (4u*1024u*1024u)
#define NDIS_NT_MAP_REGISTERS 64u
/* fx-ndis round 32 (agent H, teams): map registers are per adapter (each
 * adapter its own DMA adapter object on Windows, at most
 * NDIS_NT_MAP_REGISTERS each); a host's table holds four adapters' sets. */
#define NDIS_NT_MAP_RANGES 4u
#define NDIS_NT_MAP_POOL (NDIS_NT_MAP_REGISTERS*NDIS_NT_MAP_RANGES)
#define NDIS_NT_DMA_RESERVATION (128u*1024u)
#define NDIS_NT_SUCCESS 0u
#define NDIS_NT_TIMEOUT 0x102u
#define NDIS_NT_CANCELLED 0xc0000120u
#define NDIS_NT_INVALID 0xc000000du
#define NDIS_NT_SMALL 0xc0000023u
#define NDIS_NT_NOT_FOUND 0xc0000034u
#define NDIS_NT_PENDING 0x103u
/* NT callback objects (ExCreateCallback) and void foreign calls. Bounds are
 * per host; overflow is an ordinary failure or a contained adapter fault. */
#define NDIS_NT_CALLBACKS 8u
#define NDIS_NT_REGISTRATIONS 16u
#define NDIS_NT_DEFERRED 32u
/* fx-ndis round 32: kernel-queued calls starting at a raised IRQL at once. */
#define NDIS_NT_RAISED 4u
#define NDIS_NT_CALLBACK_NAME 64u /* UTF-16 units */
/* System callback objects (Microsoft "Using a System-Defined Callback Object"). */
enum ndis_nt_system_callback { NDIS_NT_CALLBACK_DRIVER=0, NDIS_NT_CALLBACK_POWER_STATE=1,
                               NDIS_NT_CALLBACK_SET_SYSTEM_TIME=2, NDIS_NT_CALLBACK_PROCESSOR_ADD=3 };
/* \Callback\PowerState Argument1 values (wdm.h PO_CB_*). */
#define NDIS_NT_PO_CB_AC_STATUS 1u
#define NDIS_NT_PO_CB_SYSTEM_STATE_LOCK 3u
/* Round 11: the \\Callback namespace is global, as on Windows; driver-created
 * objects are kernel records shared by every driver host (each host holds a
 * proxy identity in its own pool). Bounded; exhaustion is an ordinary
 * STATUS_INSUFFICIENT_RESOURCES. */
#define NDIS_NT_GLOBAL_CALLBACKS 16u
enum ndis_nt_deferred_kind { NDIS_NT_DEFERRED_FREE=0, NDIS_NT_DEFERRED_WORK=1, NDIS_NT_DEFERRED_NOTIFY=2,
                             NDIS_NT_DEFERRED_REMOTE=3 /* another host's ExNotifyCallback step */,
                             NDIS_NT_DEFERRED_CALL=4 /* round 32 (agent G): ndis_nt_deferred_call */ };
enum ndis_nt_deferred_state { NDIS_NT_DEFERRED_PENDING=1, NDIS_NT_DEFERRED_QUEUED=2, NDIS_NT_DEFERRED_RUNNING=3 };
struct ndis_nt_string { uint16_t length,maximum; uint32_t buffer; };
struct ndis_nt_mdl32 {
    uint32_t next;
    uint16_t size,flags;
    uint32_t process,mapped,start,bytes,offset;
};
struct ndis_nt_segment { uint32_t physical,bytes; };
struct ndis_nt_ops {
    void *context;
    int (*read)(void *,uint32_t,void *,uint32_t);
    int (*write)(void *,uint32_t,const void *,uint32_t);
    uint64_t (*now)(void *); /* monotonic 100 ns units, not a CPU guess */
    uint64_t (*system_time)(void *); /* NT epoch, validated real clock */
    int (*enqueue)(void *,uint32_t function,unsigned argc,const uint32_t *,uint32_t *token);
    bool (*cancel)(void *,uint32_t token);
    /* Wait rechecks predicate after publication under the scheduler's UP
     * exclusion, with cancellation and absolute monotonic deadline. */
    bool (*wait)(void *,bool (*predicate)(void *),void *,uint64_t deadline);
    void (*wake)(void *);
    /* Optional: PASSIVE work and INLINE callback-notification calls, and the
     * kernel-owned result of an INLINE call. Absent: those services fault. */
    int (*call)(void *,enum ndis_host_kind,uint32_t function,unsigned argc,const uint32_t *,uint32_t *token);
    int (*result)(void *,uint32_t token,uint32_t *value);
    /* Optional: the time of day KeQuerySystemTime reports (NT epoch), even
     * while system_time is withheld from absolute timers. 0: unknown. */
    uint64_t (*time_of_day)(void *);
    /* Optional: Windows' expansion nonpaged pool. grow backs `pages` zeroed,
     * physically contiguous, pinned pages at the user address va, charged to
     * the host's quota, and returns their physical base and original ledger
     * token; shrink unmaps, unpins and frees them (0 on success; a failure
     * keeps the run retained, never reused). Absent: the initial arena is the
     * whole pool. */
    int (*grow)(void *,uint32_t va,uint32_t pages,uint32_t *physical,struct mm_pin *pin);
    int (*shrink)(void *,uint32_t va,uint32_t pages,uint32_t physical,struct mm_pin *pin);
    /* Optional: zeroed kernel-private bookkeeping storage charged to the same
     * quota (bytes > 0), or the release of `old` (bytes == 0). */
    void *(*store)(void *,void *old,uint32_t old_bytes,uint32_t bytes);
};
/* One pool allocation; records are kept sorted by address. */
struct ndis_nt_allocation { uint32_t address,bytes,tag,run; bool paged,live,host; };
/* A physically contiguous pool run: run 0 is the initial arena, the others
 * are expansion runs (one page of small allocations, or one large one). */
struct ndis_nt_run {
    uint32_t address,pages,physical,live,views;
    struct mm_pin pin; /* the run's original ledger token */
    bool used,small,retained;
};
struct ndis_nt_callback {
    uint32_t address,references;
    uint16_t name[NDIS_NT_CALLBACK_NAME];
    uint8_t units,system;
    bool multiple,permanent,live;
    uint8_t global; /* 1 + the kernel record of a shared driver object; 0 host-local or system */
    uint32_t global_serial;
};
struct ndis_nt_registration { uint32_t address,object,function,context,sequence; bool live; };
struct ndis_nt_runtime;
struct ndis_nt_deferred {
    uint32_t function,arguments[3],token,item,registration,serial;
    uint8_t kind,state,argc;
    /* REMOTE: the notifying host, its parked depth and chain identity; the
     * routine runs at PASSIVE_LEVEL, or DISPATCH_LEVEL for a DISPATCH caller. */
    uint8_t dispatch,source_depth;
    struct ndis_nt_runtime *source;
    uint32_t source_chain;
};
struct ndis_nt_runtime {
    struct ndis_user_host *host;
    struct ndis_nt_ops ops;
    uint32_t arena,bytes,pin_offset;
    struct mm_pin pin; /* allocator's original token, never user-supplied */
    /* host: an object identity the driver may not free as pool memory.
     * allocation[0..allocation_count) are live, sorted by address. */
    struct ndis_nt_allocation *allocation;
    unsigned allocation_count,allocation_capacity;
    struct ndis_nt_run *run;
    unsigned run_count,run_capacity;
    uint32_t window,window_bytes,committed,store_bytes,peak;
    uint32_t window_used[NDIS_NT_POOL_WINDOW_LIMIT/4096/32];
    struct ndis_nt_allocation allocation_initial[NDIS_NT_ALLOCS];
    struct ndis_nt_run run_initial[NDIS_NT_RUNS];
    struct { uint32_t address,holder; uint8_t old_irql; bool initialized,held,dpc; } lock[NDIS_NT_OBJECTS];
    struct { uint32_t address,callback,context,token,running_token; bool live,queued; } dpc[NDIS_NT_OBJECTS];
    struct { uint32_t address; int32_t count,limit; bool live,notification; } event[NDIS_NT_OBJECTS];
    struct { uint32_t address,buffer,bytes; bool live,mapped; } mdl[NDIS_NT_OBJECTS];
    struct { uint32_t address,dpc; uint64_t due,period; bool live,armed; } timer[NDIS_NT_OBJECTS];
    uint8_t irql_stack[NDIS_HOST_DEPTH];unsigned irql_depth;
    unsigned callback_irql_depth[NDIS_HOST_DEPTH];
    /* fx-ndis round 32: calls that start at a raised IRQL (ndis_nt_call_raised). */
    struct { uint32_t token;uint8_t below,level;bool live,started,conflict;bool *hold; } raised[NDIS_NT_RAISED];
    struct { struct mm_pin pin;uint32_t mdl,bytes;bool active; } dma[NDIS_NT_MAP_POOL];
    /* map_registers: every adapter's reserved count together (0: none);
     * map_range: each adapter's set (owner: its adapter handle, 0 the
     * single-adapter callers), base/count in dma[] and its maximum buffer. */
    unsigned map_registers;uint32_t dma_bytes;
    struct { uint32_t owner,maximum;unsigned base,count;bool live; } map_range[NDIS_NT_MAP_RANGES];
    struct {
        struct trap_frame frame;
        uint32_t object[NDIS_NT_OBJECTS],token,generation,result;
        unsigned count;
        uint64_t due;
        bool active,parked,ready,all,boolean_result,delay;
        /* ExNotifyCallback: registrations called in order, one INLINE call
         * at a time at the caller's IRQL, the caller parked meanwhile. */
        bool notify;
        uint32_t notify_object,notify_arguments[2],notify_sequence,notify_call;
        /* A shared object's chain spans hosts in global registration order:
         * remote, a step queued in another host; remote_done, it returned. */
        bool remote,remote_done;
        uint8_t notify_global,notify_irql;
        uint32_t notify_chain;
    } wait[NDIS_HOST_DEPTH];
    struct ndis_nt_callback callback[NDIS_NT_CALLBACKS];
    struct ndis_nt_registration registration[NDIS_NT_REGISTRATIONS];
    struct ndis_nt_deferred deferred[NDIS_NT_DEFERRED];
    uint32_t registration_sequence,deferred_serial;
    bool member; /* joined the global \\Callback namespace */
    /* fx-ndis round 20: the WDM device objects NdisMGetDeviceProperty
     * returned (pool records): the PCI bus driver's PDO, which is also the
     * next device object below NDIS's FDO. 0 until first requested. */
    uint32_t device_pdo,device_fdo;
    /* fx-ndis round 25: in a bus-driver host, the bus driver's child PDO the
     * miniport binds to (ndis_nt_pnp_child_bind): NdisMGetDeviceProperty
     * then returns it as the PDO and the next device, with NDIS's FDO
     * attached above it; device_pdo is the PCI PDO the bus driver's FDO is
     * attached to (ndis_nt_pci_pdo). */
    uint32_t device_child;
};
int ndis_nt_init(struct ndis_nt_runtime *,struct ndis_user_host *,const struct ndis_nt_ops *,
                  uint32_t arena,uint32_t bytes,const struct mm_pin *,uint32_t pin_offset);
void ndis_nt_stop(struct ndis_nt_runtime *);
int ndis_nt_raise(struct ndis_nt_runtime *,uint8_t level,uint8_t *old);
int ndis_nt_lower(struct ndis_nt_runtime *,uint8_t old);
int ndis_nt_lock_init(struct ndis_nt_runtime *,uint32_t address);
int ndis_nt_lock(struct ndis_nt_runtime *,uint32_t address,bool at_dpc,uint8_t *old);
int ndis_nt_unlock(struct ndis_nt_runtime *,uint32_t address,bool at_dpc,uint8_t old);
uint32_t ndis_nt_pool(struct ndis_nt_runtime *,uint32_t type,uint32_t bytes,uint32_t tag);
/* fx-ndis round 19: the same pool with a minimum alignment (a power of two
 * from 8 to 4096; ExAllocatePoolWithTag's cache-aligned pool types). */
uint32_t ndis_nt_pool_aligned(struct ndis_nt_runtime *,uint32_t type,uint32_t bytes,uint32_t tag,uint32_t alignment);
int ndis_nt_free(struct ndis_nt_runtime *,uint32_t address);
/* Enable expansion at [window, window+bytes): page aligned, outside the
 * initial arena, at most NDIS_NT_POOL_WINDOW_LIMIT. Requires ops.grow/shrink. */
int ndis_nt_pool_window(struct ndis_nt_runtime *,uint32_t window,uint32_t bytes);
/* The allocation starting exactly at address, or NULL. */
const struct ndis_nt_allocation *ndis_nt_allocation_at(const struct ndis_nt_runtime *,uint32_t address);
/* The allocation wholly containing [address, address+bytes), or NULL. */
const struct ndis_nt_allocation *ndis_nt_allocation_containing(const struct ndis_nt_runtime *,uint32_t address,uint32_t bytes);
/* Physical address of [address, address+bytes) when it lies inside one pool
 * run (each run is physically contiguous); the run's ledger token in *pin. */
bool ndis_nt_pool_physical(const struct ndis_nt_runtime *,uint32_t address,uint32_t bytes,
                           uint32_t *physical,const struct mm_pin **pin);
/* The pool run wholly containing the physical range, or -1 (views). */
int ndis_nt_pool_run_of(const struct ndis_nt_runtime *,uint32_t physical,uint32_t bytes);
/* A user view of a run's pages exists: the run is not released until the
 * view goes, even when its last allocation is freed. */
int ndis_nt_pool_view(struct ndis_nt_runtime *,unsigned run,bool add);
/* Return every expansion run and the grown bookkeeping storage (discard).
 * 0 when a run's unpin failed: those pages stay retained. */
int ndis_nt_pool_release(struct ndis_nt_runtime *);
int ndis_nt_dpc_init(struct ndis_nt_runtime *,uint32_t object,uint32_t function,uint32_t context);
int ndis_nt_dpc_insert(struct ndis_nt_runtime *,uint32_t object,uint32_t arg1,uint32_t arg2);
int ndis_nt_dpc_remove(struct ndis_nt_runtime *,uint32_t object);
void ndis_nt_dpc_started(struct ndis_nt_runtime *,uint32_t token);
/* fx-ndis round 32: a queued call that starts holding a lock at a raised
 * IRQL, as the I/O manager's IoCancelIrp calls a cancel routine (ReactOS
 * 0.4.15 ntoskrnl/io/iomgr/irp.c: IoAcquireCancelSpinLock raises to
 * DISPATCH_LEVEL from the caller's APC_LEVEL, NtCancelIoFile and
 * IoCancelThreadIo; the routine releases the lock with
 * IoReleaseCancelSpinLock(Irp->CancelIrql)). When the host takes the call
 * whose token is registered, `below` is pushed on the IRQL stack (for the
 * release to restore), the IRQL becomes `level` and *hold is set (a hold
 * already set marks a conflict). raised_end reports whether the call
 * started and whether it conflicted, and forgets it. 0 when the table is
 * full or the arguments are invalid. */
int ndis_nt_call_raised(struct ndis_nt_runtime *,uint32_t token,uint8_t below,uint8_t level,bool *hold);
void ndis_nt_call_raised_end(struct ndis_nt_runtime *,uint32_t token,bool *started,bool *conflict);
int ndis_nt_event_init(struct ndis_nt_runtime *,uint32_t object,bool notification,int32_t count,int32_t limit);
int ndis_nt_event_set(struct ndis_nt_runtime *,uint32_t object,int32_t increment,int32_t *previous);
int ndis_nt_event_reset(struct ndis_nt_runtime *,uint32_t object,int32_t *previous);
uint32_t ndis_nt_wait(struct ndis_nt_runtime *,uint32_t object,const int64_t *timeout);
uint32_t ndis_nt_wait_begin(struct ndis_nt_runtime *,const uint32_t *,unsigned count,
                            bool all,const int64_t *timeout,bool boolean_result);
int ndis_nt_wait_park(struct ndis_nt_runtime *,struct trap_frame *);
/* 1 resumed, 0 no wait, -1 top callback still waiting. */
int ndis_nt_wait_resume(struct ndis_nt_runtime *,struct trap_frame *);
uint32_t ndis_nt_delay_begin(struct ndis_nt_runtime *,uint64_t delta_100ns);
int ndis_nt_timer_init(struct ndis_nt_runtime *,uint32_t object);
int ndis_nt_timer_set(struct ndis_nt_runtime *,uint32_t object,int64_t due,uint32_t period_ms,uint32_t dpc,bool *was_set);
int ndis_nt_timer_cancel(struct ndis_nt_runtime *,uint32_t object,bool *was_set);
void ndis_nt_poll(struct ndis_nt_runtime *);
uint32_t ndis_nt_mdl(struct ndis_nt_runtime *,uint32_t buffer,uint32_t bytes);
uint32_t ndis_nt_map_mdl(struct ndis_nt_runtime *,uint32_t mdl,uint32_t mode,uint32_t cache,uint32_t requested);
int ndis_nt_free_mdl(struct ndis_nt_runtime *,uint32_t mdl);
uint32_t ndis_nt_unicode_append(struct ndis_nt_runtime *,uint32_t destination,uint32_t source,bool append);
int ndis_nt_unicode_equal(struct ndis_nt_runtime *,uint32_t first,uint32_t second,bool ignore_case,bool *equal);
int ndis_nt_dma_reserve(struct ndis_nt_runtime *,unsigned base_count,uint32_t maximum_buffer);
/* fx-ndis round 32 (agent H): the map registers of one adapter (owner: its
 * NDIS adapter handle; NdisMAllocateMapRegisters once per adapter), *base
 * its first index in dma[]; ndis_nt_dma_reserve is owner 0. Release refuses
 * while one of the set is mapped; an owner without a set releases nothing. */
int ndis_nt_dma_reserve_for(struct ndis_nt_runtime *,uint32_t owner,unsigned base_count,uint32_t maximum_buffer,unsigned *base);
int ndis_nt_dma_release_for(struct ndis_nt_runtime *,uint32_t owner);
int ndis_nt_dma_start(struct ndis_nt_runtime *,unsigned index,uint32_t mdl,enum mm_direction,
                       uint32_t mask,uint32_t alignment,uint32_t boundary,uint32_t maximum_segment,
                       struct ndis_nt_segment *,unsigned *count);
int ndis_nt_dma_complete(struct ndis_nt_runtime *,unsigned index,uint32_t generation,uint32_t ticket);
int ndis_nt_dma_release(struct ndis_nt_runtime *);
/* ExCreateCallback: returns an NTSTATUS; writes the object to output only on
 * success. Names are host-local except the system objects. */
uint32_t ndis_nt_callback_create(struct ndis_nt_runtime *,uint32_t output,uint32_t attributes,bool create,bool multiple);
/* ExRegisterCallback: registration address, 0 for an ordinary refusal. */
uint32_t ndis_nt_callback_register(struct ndis_nt_runtime *,uint32_t object,uint32_t function,uint32_t context);
int ndis_nt_callback_unregister(struct ndis_nt_runtime *,uint32_t registration);
/* ExNotifyCallback: 0 when no routine is registered, NDIS_NT_PENDING when the
 * calling continuation parks until every registration has returned. */
uint32_t ndis_nt_callback_notify(struct ndis_nt_runtime *,uint32_t object,uint32_t argument1,uint32_t argument2);
/* Join/leave the kernel's global \\Callback namespace. Without joining, driver
 * objects stay host-local (single-host fixtures). Leaving (also at stop)
 * drops this host's references and releases callers waiting on its steps. */
int ndis_nt_namespace_join(struct ndis_nt_runtime *);
void ndis_nt_namespace_leave(struct ndis_nt_runtime *);
/* Diagnostics: hosts referencing the shared record named (exact ASCII), or
 * -1 when no record exists (a permanent record may have none). */
int ndis_nt_namespace_hosts(const char *name);
/* ObfReferenceObject/ObfDereferenceObject on an object this host issued. */
int ndis_nt_object_reference(struct ndis_nt_runtime *,uint32_t object,bool add,uint32_t *count);
/* Kernel producer: every registration on a system object is called at
 * PASSIVE_LEVEL with (context, argument1, argument2), in registration order.
 * Returns the number queued, or -1 after a contained fault. */
int ndis_nt_callback_system(struct ndis_nt_runtime *,unsigned system,uint32_t argument1,uint32_t argument2);
/* True when no system notification is pending, queued or running. */
bool ndis_nt_callback_idle(const struct ndis_nt_runtime *);
/* NdisScheduleWorkItem: Routine(WorkItem, Context) at PASSIVE_LEVEL. */
int ndis_nt_work_schedule(struct ndis_nt_runtime *,uint32_t item);
/* fx-ndis round 32 (agent G): function(args[0..argc)) (argc <= 3) queued
 * once in the host, at DISPATCH_LEVEL when dispatch, in FIFO order with
 * the work items (NdisIMQueueMiniportCallback's MiniportCallback). 1
 * queued; 0 when the backlog is full or the routine is not the host's code
 * (nothing queued, no fault). fx-ndis round 33 (agent B): the host's code is
 * its image or any module of the image's module set (ntimage.h
 * ntimage_executable; native.c gives the host image the host's set, images
 * loaded into the running host included), so an intermediate driver loaded
 * as a module beside the miniport has its MiniportCallback deferred too. */
int ndis_nt_deferred_call(struct ndis_nt_runtime *,uint32_t function,unsigned argc,const uint32_t *args,bool dispatch);
/* Host-owned pool memory (object identities, NdisOpenFile contents): the
 * driver can read it but NdisFreeMemory/ExFreePool on it is a fault. */
uint32_t ndis_nt_host_pool(struct ndis_nt_runtime *,uint32_t bytes,uint32_t tag);
void ndis_nt_host_free(struct ndis_nt_runtime *,uint32_t address);
/* A void foreign call (NT DPC, work item, notification) returned. */
bool ndis_nt_void_done(struct ndis_nt_runtime *,uint32_t token);
/* fx-ndis round 19: counted strings (ReactOS sdk/lib/rtl/unicode.c
 * semantics, the system ANSI code page). Init: 1, or 0 after a contained
 * fault. Conversions return the NTSTATUS with *ok, or 0 with !*ok after a
 * contained fault. */
uint16_t ndis_nt_upcase(uint16_t);
int ndis_nt_ansi_init(struct ndis_nt_runtime *,uint32_t dest,uint32_t source);
int ndis_nt_unicode_init(struct ndis_nt_runtime *,uint32_t dest,uint32_t source);
uint32_t ndis_nt_ansi_to_unicode(struct ndis_nt_runtime *,uint32_t dest,uint32_t source,bool allocate,bool *ok);
uint32_t ndis_nt_unicode_to_ansi(struct ndis_nt_runtime *,uint32_t dest,uint32_t source,bool allocate,bool *ok);
uint32_t ndis_nt_initialize_string(struct ndis_nt_runtime *,uint32_t dest,uint32_t ansi_text,bool *ok);
uint32_t ndis_nt_uptime_ms(struct ndis_nt_runtime *);
int ndis_nt_unicode_free(struct ndis_nt_runtime *,uint32_t string);
/* fx-ndis round 32 (agent G): what still refers to [base, base+bytes), an
 * image about to leave the host, as Windows checks before it frees a
 * driver image (Microsoft "Bug Check 0xC7 TIMER_OR_DPC_INVALID": a timer
 * object, a DPC object or a DPC routine in memory being freed; "Bug Check
 * 0xCE DRIVER_UNLOADED_WITHOUT_CANCELLING_PENDING_OPERATIONS": DPCs,
 * worker threads and such items not cancelled before unload): an armed
 * timer whose object or DPC (object or routine) lies there, a queued or
 * running DPC whose object or routine lies there, a work item or callback
 * notification whose routine lies there, a callback registration whose
 * routine lies there. 1 for a timer or DPC (0xC7), 2 for the others
 * (0xCE), with *what (a static name) and *address set; 0 when nothing does. */
int ndis_nt_pending_in(const struct ndis_nt_runtime *,uint32_t base,uint32_t bytes,const char **what,uint32_t *address);
#endif
