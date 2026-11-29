/* fx-ndis round 31 (lead decision 4): user space's requests to the control
 * devices NDIS drivers create with NdisMRegisterDevice (call 108,
 * CIUKI_SYS_NDIS_DEVICE; abi.h struct ciuki_ndis_device), as the Windows I/O
 * manager serves CreateFile("\\.\X"), DeviceIoControl and CloseHandle on a
 * device object (docs/design/ndis-user-host.md, "Round 31:
 * NdisMRegisterDevice"). The handle table and the request sequence; the
 * kernel binding (installed hosts, privilege, user copies) is
 * control_syscall.c. Freestanding: host tests drive it with model hosts.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_CONTROL_DEVICE_H
#define CIUKI_NDIS_CONTROL_DEVICE_H
#include <stdbool.h>
#include <stdint.h>
#include "nt_services.h"
/* Open handles system-wide; the bound of one request's wait (the bound
 * every other host IRP has, bus.h NDIS_BUS_CALL_US: a dispatch routine
 * that does not return, or an IRP not completed, within it is a hang and
 * stops the host as a fault, with its attempt record). */
#define NDIS_CONTROL_HANDLES 32u
#define NDIS_CONTROL_CALL_US 2000000u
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
};
struct ndis_control_handle {
    uint32_t id,owner,generation;
    uint16_t host;
    uint8_t open;
    bool live,orphan;
};
struct ndis_control {
    struct ndis_control_handle handle[NDIS_CONTROL_HANDLES];
    uint32_t next_id;
};
/* One request (abi.h CIUKI_NDIS_DEVICE_*). in: operation, owner (the
 * caller's process), name/access/share (OPEN), handle (IOCTL, CLOSE),
 * code, input[0..input_bytes), output[0..output_bytes) holding the caller's
 * output buffer as it is now (read for METHOD_IN_DIRECT/OUT_DIRECT/NEITHER)
 * and receiving the bytes written (written). out: handle (OPEN), status,
 * information, written. */
struct ndis_control_io {
    uint32_t operation,owner,handle,access,share,code;
    char name[64];
    const void *input;uint32_t input_bytes;
    void *output;uint32_t output_bytes;
    uint32_t status,information,written;
};
/* 0 when the request reached the driver (io->status is its NTSTATUS), or a
 * negative errno (abi.h call 108). */
int ndis_control_execute(struct ndis_control *,const struct ndis_control_env *,struct ndis_control_io *);
/* The process's handles are orphaned (their IRP_MJ_CLEANUP/CLOSE are owed). */
unsigned ndis_control_process_exit(struct ndis_control *,uint32_t owner);
/* Close every orphaned handle (CLEANUP, CLOSE; each bounded as above);
 * returns how many were closed. */
unsigned ndis_control_close_orphans(struct ndis_control *,const struct ndis_control_env *);
/* Another host than except holds the \\.\ name leaf. */
bool ndis_control_link_taken(const struct ndis_control_env *,const char *leaf,unsigned except);
#endif
