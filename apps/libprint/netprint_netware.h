/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 20: the NetWare print provider of the spooler, as Windows 98's Microsoft Client for NetWare Networks prints to
 * \\server\queue: the spooler opens the UNC printer, the client attaches to the NetWare server (the server is found by its Service
 * Advertising Protocol broadcast, not by a NetBIOS name), logs in to its bindery, finds the print queue by name and puts the document into
 * it as a queue job (create the job and its file, write the data, close and start the job). The job file is written at sequential offsets as
 * the spooler hands the data over; a connection that is lost loses the unfinished job (the server discards it), and the spooler resends the
 * copy from byte 0, exactly as for the SMB provider (netprint.h). The wire work is pointprint_ncp_ipx.h (SAP, NCP over IPX, login, packet
 * signing); this unit only maps one spooler handle to one NetWare connection and one queue job.
 *
 * Credentials (continuation 21, as Windows 98's Client for NetWare Networks). The login uses, in order: the credentials the environment's callback supplies
 * for the server (tests, a session override); the user's cached credential for that server (nwcred.h: the per-user password list that "Enter Network Password"
 * fills; the GUEST account only when the user chose it); and otherwise the user is asked: the open fails with EACCES, the environment's need_password
 * callback records the want and tells the user, and the job waits Offline on this computer until the answer is in the cache. A refused cached credential
 * is a want as well. Nothing is sent to a server without a credential and the GUEST account is never tried on its own.
 *
 * Provider order. A server name can be a NetBIOS name or a NetWare server; Windows tries its providers in turn. The chain asks the
 * canonical (SMB) provider first and falls back to NetWare only when SMB reports that no such server exists (ENOENT, ENODEV, ENXIO,
 * EHOSTUNREACH, ENETUNREACH, EADDRNOTAVAIL); an SMB server that exists and refuses (EACCES, EPERM) or is slow (ETIMEDOUT) is never retried
 * as NetWare. A handle of the NetWare half is CP_NETWARE_BASE + slot. */
#ifndef CIUKI_PRINT_NETPRINT_NETWARE_H
#define CIUKI_PRINT_NETPRINT_NETWARE_H
#include "netprint.h"
#include "netprint_order.h"
#include "nwcred.h"
#include "pointprint_ncp_ipx.h"
#include "pointprint_nds_conn.h"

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
    /* Continuation 21. The user's credential cache: 0 and the folder of netware.pwl, or -ENOENT (no cache: no credential survives). NULL: no cache. */
    int (*cache_path)(void *ctx, char *out, size_t cap);
    /* A queue needs a credential the user has not given (or the cached one was refused): the worker records it and tells the user (once per server). */
    void (*need_password)(void *ctx, const char *server, const char *target);
    /* Round c25: Microsoft Service for NetWare Directory Services (netprint_nds.h). All three are needed for an NDS logon; with any of them NULL, or no preferred tree, a NetWare 4.x server is
     * reached through its bindery emulation as before. random: cryptographic entropy (the kernel pool); 0 or a negative errno. nds_config: 0 and the preferred tree and name context,
     * -ENOENT when Service for NDS is not set up. nds_credentials: like `credentials` for a tree (0 with the NDS user name, at most 127 characters, and the password; -ENOENT: the user's cache
     * decides; another negative errno ends the open with that error); may be NULL. */
    int (*random)(void *ctx, void *buf, size_t n);
    int (*nds_config)(void *ctx, struct pp_nds_config *out);
    int (*nds_credentials)(void *ctx, const char *tree, char *user, size_t user_cap, char *password, size_t password_cap);
};
/* Continuation 21 (Enter Network Password for NetWare): connects as the user would at the prompt and checks the credential: SAP lookup of `server`, connection,
 * negotiation, bindery login of `user` with `password` (user "GUEST" with an empty password is the guest choice), logout. On 0 *out holds what the cache keeps
 * (nwcred.h; the stored form, never the password) and, when the server says the password has expired, the login still counts. -ENOENT: no such server
 * (no SAP answer), -EACCES: refused, the other errnos are the transport's. The caller's buffers are the caller's to wipe; `out` is cleared on a failure. */
int cp_netware_verify(const struct cp_netware_env *, const char *server, const char *user, const char *password, struct cp_nwcred *out);
/* Round c25 (Enter Network Password for an NDS tree): the same check through Microsoft Service for NDS: SAP lookup of `server` (the NDS tree name is also found by its SAP type 0x0278 when it is
 * the preferred tree), connection, negotiation, the directory's own logon (pp_nds_logon: password login and authentication of the connection), logout. -ENOTSUP before anything is sent when
 * Service for NDS is not set up or the server is not a directory server of the preferred tree (the caller uses cp_netware_verify); -EACCES for a refused user or password (an unknown user
 * included); -ENOENT: no such server; the transport's errors. On 0 *out holds the entry the password list keeps (tree, the user name as typed, the password); cleared on a failure. */
int cp_netware_verify_nds(const struct cp_netware_env *, const char *server, const char *user, const char *password, struct cp_ndscred *out);
/* Round c26 (Windows 98's Passwords control panel, "Change Other Passwords" for "NetWare or compatible network" and for Service for NDS): changes the password of `user` on a NetWare server
 * (nds 0: the bindery's Keyed Change Password, ncpfs ncp_change_login_passwd; `server` is the server's name) or in the directory (nds 1: `server` is a server of the preferred tree or the tree's
 * name; the user is logged in with the old password, which proves it, and the directory's change verb of ncpfs NWDSChangeObjectPassword follows). Neither password is kept; on success the
 * user's cached credential for that server or tree, when it names the same user, is replaced by the new one (a cache that cannot be written leaves the stale one: the next use asks again).
 * 0, -EINVAL (empty or over-long names and passwords: names 47 characters (bindery) or 127 (NDS), passwords 127, the new one not empty), -ENOENT (no such server or user), -EACCES (the old password
 * was refused, or the new one is not accepted), -ENOTSUP (nds 1 without Service for NDS, or a server that is no directory server of the tree), -EOPNOTSUPP (a bindery server without encrypted
 * passwords), the transport's errors. The caller's buffers are the caller's to wipe. */
int cp_netware_change_password(const struct cp_netware_env *, int nds, const char *server, const char *user, const char *old_password, const char *new_password);
/* The NetWare half alone. The environment must outlive the backend. */
const struct cp_net_backend *cp_netware_backend(const struct cp_netware_env *);
/* The chain described above; `first` may be NULL (host builds without an SMB redirector: NetWare only). */
const struct cp_net_backend *cp_netware_chain(const struct cp_net_backend *first, const struct cp_netware_env *);
/* The chain with the provider order of netprint_order.h: `order` names the provider asked first (NetWare first: SMB only when NetWare reports no such server). */
const struct cp_net_backend *cp_netware_chain_ordered(const struct cp_net_backend *first, const struct cp_netware_env *, enum cp_provider order);
/* The production environment: the kernel's AF_IPX datagram socket (pointprint_ipx_sock.h), guest credentials. */
const struct cp_netware_env *cp_netware_native_env(void);
/* The worker is stopping (async-signal-safe): every wait of the native environment ends with ECANCELED. */
void cp_netware_native_stop(void);
/* The worker's answer to "this queue needs a credential" (the environment's need_password), set before the chain is installed (spool_netware.c). */
void cp_netware_native_need_password(void (*need)(void *ctx, const char *server, const char *target), void *ctx);
/* The production wiring (the chain over the current backend of netprint.c, read from the registry order) is spool_netware.c's: this unit has no dependency on netprint.c. */
#endif
