/* Per-adapter NT5 service state; all ownership is kernel-private.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_NT_RUNTIME_H
#define CIUKI_NDIS_NT_RUNTIME_H
#include "userhost.h"
#include <ciuki/ledger.h>
#define NDIS_NT_OBJECTS 32u
#define NDIS_NT_ALLOCS 128u
#define NDIS_NT_MAP_REGISTERS 64u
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
#define NDIS_NT_CALLBACK_NAME 64u /* UTF-16 units */
/* System callback objects (Microsoft "Using a System-Defined Callback Object"). */
enum ndis_nt_system_callback { NDIS_NT_CALLBACK_DRIVER=0, NDIS_NT_CALLBACK_POWER_STATE=1,
                               NDIS_NT_CALLBACK_SET_SYSTEM_TIME=2, NDIS_NT_CALLBACK_PROCESSOR_ADD=3 };
/* \Callback\PowerState Argument1 values (wdm.h PO_CB_*). */
#define NDIS_NT_PO_CB_AC_STATUS 1u
#define NDIS_NT_PO_CB_SYSTEM_STATE_LOCK 3u
enum ndis_nt_deferred_kind { NDIS_NT_DEFERRED_FREE=0, NDIS_NT_DEFERRED_WORK=1, NDIS_NT_DEFERRED_NOTIFY=2 };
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
};
struct ndis_nt_callback {
    uint32_t address,references;
    uint16_t name[NDIS_NT_CALLBACK_NAME];
    uint8_t units,system;
    bool multiple,permanent,live;
};
struct ndis_nt_registration { uint32_t address,object,function,context,sequence; bool live; };
struct ndis_nt_deferred {
    uint32_t function,arguments[3],token,item,registration,serial;
    uint8_t kind,state,argc;
};
struct ndis_nt_runtime {
    struct ndis_user_host *host;
    struct ndis_nt_ops ops;
    uint32_t arena,bytes,pin_offset;
    struct mm_pin pin; /* allocator's original token, never user-supplied */
    /* host: an object identity the driver may not free as pool memory. */
    struct { uint32_t address,bytes,tag; bool paged,live,host; } allocation[NDIS_NT_ALLOCS];
    struct { uint32_t address,holder; uint8_t old_irql; bool initialized,held,dpc; } lock[NDIS_NT_OBJECTS];
    struct { uint32_t address,callback,context,token,running_token; bool live,queued; } dpc[NDIS_NT_OBJECTS];
    struct { uint32_t address; int32_t count,limit; bool live,notification; } event[NDIS_NT_OBJECTS];
    struct { uint32_t address,buffer,bytes; bool live,mapped; } mdl[NDIS_NT_OBJECTS];
    struct { uint32_t address,dpc; uint64_t due,period; bool live,armed; } timer[NDIS_NT_OBJECTS];
    uint8_t irql_stack[NDIS_HOST_DEPTH];unsigned irql_depth;
    unsigned callback_irql_depth[NDIS_HOST_DEPTH];
    struct { struct mm_pin pin;uint32_t mdl,bytes;bool active; } dma[NDIS_NT_MAP_REGISTERS];
    unsigned map_registers;uint32_t dma_bytes,map_maximum_buffer;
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
    } wait[NDIS_HOST_DEPTH];
    struct ndis_nt_callback callback[NDIS_NT_CALLBACKS];
    struct ndis_nt_registration registration[NDIS_NT_REGISTRATIONS];
    struct ndis_nt_deferred deferred[NDIS_NT_DEFERRED];
    uint32_t registration_sequence,deferred_serial;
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
int ndis_nt_free(struct ndis_nt_runtime *,uint32_t address);
int ndis_nt_dpc_init(struct ndis_nt_runtime *,uint32_t object,uint32_t function,uint32_t context);
int ndis_nt_dpc_insert(struct ndis_nt_runtime *,uint32_t object,uint32_t arg1,uint32_t arg2);
int ndis_nt_dpc_remove(struct ndis_nt_runtime *,uint32_t object);
void ndis_nt_dpc_started(struct ndis_nt_runtime *,uint32_t token);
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
/* Host-owned pool memory (object identities, NdisOpenFile contents): the
 * driver can read it but NdisFreeMemory/ExFreePool on it is a fault. */
uint32_t ndis_nt_host_pool(struct ndis_nt_runtime *,uint32_t bytes,uint32_t tag);
void ndis_nt_host_free(struct ndis_nt_runtime *,uint32_t address);
/* A void foreign call (NT DPC, work item, notification) returned. */
bool ndis_nt_void_done(struct ndis_nt_runtime *,uint32_t token);
#endif
