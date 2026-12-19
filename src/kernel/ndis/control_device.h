/* fx-ndis round 31 (lead decision 4): user space's requests to the control
 * devices NDIS drivers create with NdisMRegisterDevice (call 110,
 * CIUKI_SYS_NDIS_DEVICE; abi.h struct ciuki_ndis_device), as the Windows I/O
 * manager serves CreateFile("\\.\X"), DeviceIoControl and CloseHandle on a
 * device object (docs/design/ndis-user-host.md, "Round 31:
 * NdisMRegisterDevice"). The handle table and the request sequence; the
 * kernel binding (installed hosts, privilege, user copies) is
 * control_syscall.c. Freestanding: host tests drive it with model hosts.
 *
 * fx-ndis round 32 (lead decision 2; "Round 32: pended control IRPs,
 * cancellation, overlapped I/O"): several requests per host and per handle,
 * a pended IRP without a time bound, IoCancelIrp from user space and from
 * thread/process exit (IoCancelThreadIo, the 5-minute disassociation),
 * IRP_MJ_CLOSE when the file object's last IRP completed, overlapped
 * handles whose pended requests are collected with WAIT.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_CONTROL_DEVICE_H
#define CIUKI_NDIS_CONTROL_DEVICE_H
#include <stdbool.h>
#include <stdint.h>
#include "nt_services.h"
/* File objects system-wide (a closed one waiting for its IRPs included),
 * requests in progress system-wide, the bound of a dispatch or cancel
 * routine's return (the bound every other host call has, bus.h
 * NDIS_BUS_CALL_US: a routine that does not return within it is a hang and
 * stops the host as a fault, with its attempt record), and IoCancelThreadIo's
 * wait for cancelled IRPs: 3000 waits of 100 ms (ReactOS 0.4.15
 * ntoskrnl/io/iomgr/irp.c; Microsoft "Canceling IRPs": "If a canceled IRP is
 * not completed within 5 minutes, the I/O manager considers the IRP timed
 * out. Such IRPs are disassociated from the thread, and an error is logged
 * for the device that currently owns the IRP"). A pended IRP itself has no
 * bound (round 32, lead decision 2). */
#define NDIS_CONTROL_HANDLES 32u
#define NDIS_CONTROL_REQUESTS 64u
#define NDIS_CONTROL_CALL_US 2000000u
#define NDIS_CONTROL_CANCEL_US 300000000ull
#define NDIS_CONTROL_CANCEL_STEP_US 100000u
struct ndis_control_env {
    void *context;
    unsigned hosts;
    /* Host h's NT services and generation; NULL when it is not live. */
    struct ndis_nt_services *(*services)(void *,unsigned host,uint32_t *generation);
    /* Queue routine(args[0], args[1]) in host h at PASSIVE_LEVEL; 1 with its token. */
    int (*call)(void *,unsigned host,uint32_t routine,const uint32_t args[2],uint32_t *token);
    /* 1 with the routine's return value once it returned. */
    int (*result)(void *,unsigned host,uint32_t token,uint32_t *status);
    void (*poll)(void *,unsigned host);
    void (*stop)(void *,unsigned host,const char *why,uint32_t routine);
    uint64_t (*now)(void *);                       /* microseconds */
    void (*sleep)(void *);                         /* about a millisecond */
    /* Round 32, each optional. unlock/lock: the table's lock, released
     * around every wait. wait: block until ready(arg) (re-checked after
     * every wake) or the deadline (microseconds; UINT64_MAX none); 1 when
     * ready or due, 0 when the calling thread is being torn down. Without
     * it the caller polls (poll, sleep) and is never torn down. wake: the
     * table changed in a way a waiter may be waiting for. kick: background
     * work appeared (ndis_control_service should run). record: one log
     * line about host h's driver. */
    void (*unlock)(void *);
    void (*lock)(void *);
    int (*wait)(void *,bool (*ready)(void *),void *arg,uint64_t due);
    void (*wake)(void *);
    void (*kick)(void *);
    void (*record)(void *,unsigned host,const char *what);
};
struct ndis_control_handle {
    uint32_t id,owner,generation;
    uint16_t host;
    uint8_t open;
    bool live;                 /* the file object exists on its host */
    bool handle;               /* the caller's handle exists (CLOSE and exit end it) */
    bool orphan;               /* closed by its owner's exit: the background sends CLEANUP/CLOSE */
    bool overlapped;           /* FILE_FLAG_OVERLAPPED: no FO_SYNCHRONOUS_IO */
    bool busy;                 /* the file object lock, held by a synchronous request */
    bool cleanup;              /* IRP_MJ_CLEANUP sent and complete */
    bool cleanup_sent,close_sent;
    bool creating;             /* its IRP_MJ_CREATE is in progress */
    bool closing;              /* a closing thread runs its CLEANUP/CLOSE now */
};
enum ndis_control_state { NDIS_CR_FREE,NDIS_CR_DISPATCH,NDIS_CR_PENDING,NDIS_CR_COMPLETE };
struct ndis_control_request {
    uint32_t id,owner,thread,generation,handle_id,returned,status,information;
    uint32_t user_output,output_bytes;   /* an overlapped request's output, for WAIT */
    uint64_t exit_due;                    /* IoCancelThreadIo's deadline (thread or process exit only) */
    uint16_t host;
    uint8_t call;                         /* the host's call slot (NDIS_NT_CONTROL_CALLS: answered without one) */
    uint8_t handle;                       /* the file object's slot (NDIS_CONTROL_HANDLES: none) */
    uint8_t open,major;
    enum ndis_control_state state;
    bool async;                           /* overlapped: collected by WAIT */
    bool waited;                          /* a thread waits for it now */
    bool abandoned;                       /* its thread is gone: the result is discarded */
    bool background;                      /* a CLEANUP/CLOSE the background sent */
    bool sync_lock;                       /* holds its file object's lock */
    bool cancel_wanted,cancelled,disassociated;
};
struct ndis_control {
    struct ndis_control_handle handle[NDIS_CONTROL_HANDLES];
    struct ndis_control_request request[NDIS_CONTROL_REQUESTS];
    uint32_t next_id,next_request;
    uint32_t cancelling;                  /* bit per host: an IoCancelIrp's routine is in flight */
};
/* One request (abi.h CIUKI_NDIS_DEVICE_*). in: operation, owner (the
 * caller's process), thread (the calling thread), name/access/share/flags
 * (OPEN), handle (IOCTL, CLOSE, CANCEL), code, input[0..input_bytes),
 * output[0..output_bytes) holding the caller's output buffer as it is now
 * (read for METHOD_IN_DIRECT/OUT_DIRECT/NEITHER) and receiving the bytes
 * written (written), user_output (an overlapped IOCTL's output address,
 * kept for WAIT), request (WAIT, CANCEL), flags (CANCEL), target (the
 * thread of CANCEL_SYNC). out: handle (OPEN), request (a pended overlapped
 * IOCTL), status, information, written. */
struct ndis_control_io {
    uint32_t operation,owner,handle,access,share,code;
    char name[64];
    const void *input;uint32_t input_bytes;
    void *output;uint32_t output_bytes;
    uint32_t status,information,written;
    uint32_t thread,flags,request,target,user_output;
};
/* Called with the table's lock held (env lock/unlock release it around
 * waits). 0 when the request reached the driver (io->status is its
 * NTSTATUS), or a negative errno (abi.h call 110; -EINTR: the calling
 * thread is being torn down). */
int ndis_control_execute(struct ndis_control *,const struct ndis_control_env *,struct ndis_control_io *);
/* The output an overlapped request's WAIT writes: its user address and
 * byte count. 0, or -ENOENT for no such request of owner. */
int ndis_control_request_output(const struct ndis_control *,uint32_t owner,uint32_t request,uint32_t *address,uint32_t *bytes);
/* The process ended: its handles close (in the background, after its IRPs
 * were cancelled and completed or disassociated) and its requests are
 * cancelled. The thread ended: its requests are cancelled (IoCancelThreadIo).
 * Each returns how many handles and requests it marked; neither waits. */
unsigned ndis_control_process_exit(struct ndis_control *,const struct ndis_control_env *,uint32_t owner);
unsigned ndis_control_thread_exit(struct ndis_control *,const struct ndis_control_env *,uint32_t owner,uint32_t thread);
/* The background pass (with the lock held): cancels owed, results of
 * abandoned requests discarded, disassociation after 5 minutes, CLEANUP and
 * CLOSE of closed and orphaned file objects, records of stopped hosts
 * released. Returns 1 when timed work remains (run again by *due,
 * microseconds), else 0 (*due UINT64_MAX: only a completion or a kick can
 * make progress). */
int ndis_control_service(struct ndis_control *,const struct ndis_control_env *,uint64_t *due);
/* Another host than except holds the \\.\ name leaf. */
bool ndis_control_link_taken(const struct ndis_control_env *,const char *leaf,unsigned except);
#endif
