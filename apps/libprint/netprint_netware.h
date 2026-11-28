/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 20: the NetWare print provider of the spooler, as Windows 98's Microsoft Client for NetWare Networks prints to
 * \\server\queue: the spooler opens the UNC printer, the client attaches to the NetWare server (the server is found by its Service
 * Advertising Protocol broadcast, not by a NetBIOS name), logs in to its bindery, finds the print queue by name and puts the document into
 * it as a queue job (create the job and its file, write the data, close and start the job). The job file is written at sequential offsets as
 * the spooler hands the data over; a connection that is lost loses the unfinished job (the server discards it), and the spooler resends the
 * copy from byte 0, exactly as for the SMB provider (netprint.h). The wire work is pointprint_ncp_ipx.h (SAP, NCP over IPX, login, packet
 * signing); this unit only maps one spooler handle to one NetWare connection and one queue job.
 *
 * Credentials. The print worker has no user interface: the bindery login uses the credentials the environment's callback supplies for the
 * server (a per-session store the "Enter Network Password" dialog of the Printers program would feed), and otherwise the bindery's GUEST
 * account without a password, as a NetWare queue that lets EVERYONE print is used. A queue that needs a user keeps its documents offline
 * (the job waits on this computer) until a credential exists; nothing is cached in this unit.
 *
 * Provider order. A server name can be a NetBIOS name or a NetWare server; Windows tries its providers in turn. The chain asks the
 * canonical (SMB) provider first and falls back to NetWare only when SMB reports that no such server exists (ENOENT, ENODEV, ENXIO,
 * EHOSTUNREACH, ENETUNREACH, EADDRNOTAVAIL); an SMB server that exists and refuses (EACCES, EPERM) or is slow (ETIMEDOUT) is never retried
 * as NetWare. A handle of the NetWare half is CP_NETWARE_BASE + slot. */
#ifndef CIUKI_PRINT_NETPRINT_NETWARE_H
#define CIUKI_PRINT_NETPRINT_NETWARE_H
#include "netprint.h"
#include "pointprint_ncp_ipx.h"

#define CP_NETWARE_SLOTS 4u
#define CP_NETWARE_BASE 0x40000000
#define CP_NETWARE_SAP_ATTEMPTS 2u
#define CP_NETWARE_SAP_TIMEOUT_MS 500u
#define CP_NETWARE_GUEST "GUEST"
/* The NCP retransmit budget of a provider connection: ncpfs' 20 sends of 3000 ms (pointprint_ncp_ipx.h) would hold the single-threaded print worker for a
 * minute per call on a dead server, so the provider asks for 5 sends of 2000 ms (the lane's choice; a NetWare server on a LAN answers in milliseconds). */
#define CP_NETWARE_NCP_RETRIES 5u
#define CP_NETWARE_NCP_TIMEOUT_MS 2000u
struct cp_netware_env {
    void *ctx;
    /* Opens one IPX endpoint for one connection: 0 and the ops (valid until ipx_close), or a negative errno (-EAFNOSUPPORT without an IPX stack). */
    int (*ipx_open)(void *ctx, struct pp_ipx_ops *ops, void **endpoint);
    void (*ipx_close)(void *ctx, void *endpoint);
    /* The credentials for a server (name as given): 0 with a NUL-terminated user and password (at most 47 and 127 characters), -ENOENT for none
     * (the GUEST account is used), another negative errno ends the open with that error. NULL: always GUEST. */
    int (*credentials)(void *ctx, const char *server, char *user, size_t user_cap, char *password, size_t password_cap);
    int (*poll)(void *ctx);            /* the worker is not stopping: 0, else a negative errno that ends the wait (may be NULL) */
    unsigned sap_attempts, sap_timeout_ms;   /* 0: CP_NETWARE_SAP_ATTEMPTS / CP_NETWARE_SAP_TIMEOUT_MS */
    unsigned ncp_retries, ncp_timeout_ms;    /* 0: CP_NETWARE_NCP_RETRIES / CP_NETWARE_NCP_TIMEOUT_MS */
};
/* The NetWare half alone. The environment must outlive the backend. */
const struct cp_net_backend *cp_netware_backend(const struct cp_netware_env *);
/* The chain described above; `first` may be NULL (host builds without an SMB redirector: NetWare only). */
const struct cp_net_backend *cp_netware_chain(const struct cp_net_backend *first, const struct cp_netware_env *);
/* The production environment: the kernel's AF_IPX datagram socket (pointprint_ipx_sock.h), guest credentials. */
const struct cp_netware_env *cp_netware_native_env(void);
/* Installs the chain over the current backend of netprint.c with the native environment; the print worker calls it at start. 0 or -errno. */
int cp_netware_install(void);
#endif
