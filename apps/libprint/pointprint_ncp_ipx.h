/* NetWare print transport for Point and Print: SAP server lookup and an NCP service connection over IPX, and the queue job
 * send sequence (create job, write the file, close and start). Portable and host-tested; the IPX endpoint behind
 * struct pp_ipx_ops is the kernel's AF_IPX datagram socket (src/kernel/net/ipx.c, docs/design/win32-ipx.md).
 * Wire facts (all from ncpfs 2.2.6-9, https://sources.debian.org/data/main/n/ncpfs/2.2.6-9/, GPL; pinned in
 * printing-point-and-print.md, "Continuation 18: NetWare"):
 *   include/ncp/kernel/ncp.h  NCP_PTYPE 0x11, NCP_PORT 0x0451, request types 0x1111 (allocate slot), 0x2222 (request),
 *                             0x5555 (deallocate slot), replies 0x3333, positive ack 0x9999; request header 7 bytes
 *                             (type BE, sequence, connection low, task, connection high, function), reply header 8 bytes
 *                             (type, sequence, connection low, task, connection high, completion code, connection state);
 *   lib/ncplib.c  do_ncp_call: the sequence increments once per call and retransmissions reuse it; at most 20 sends, 3000 ms
 *                 for each; a reply that is not 0x3333 or whose sequence/connection does not match is dropped without
 *                 consuming a retry (0x9999 is therefore ignored); ncp_connect_ipx_addr/ncp_finish_connect: the slot request
 *                 carries one zero body byte with connection 0xFFFF and the reply's connection number is used afterwards,
 *                 with the sequence restarting at 0 (the first request then has sequence 1);
 *   include/ncp/ipxlib.h, lib/resolve.c  SAP: IPX packet type 4, socket 0x0452; nearest query 0x0003 (4 bytes), specific
 *                 query 0x000E (60 bytes: type, server type, name[48] upper case, eight 0xFF), responses 0x0004/0x000F with
 *                 64-byte entries (server type, name[48], network[4], node[6], socket[2], intermediate networks[2]) from
 *                 offset 2, at least 66 bytes; file server type 0x0004;
 *   lib/filemgmt.c ncp_write: function 73, request = reserved 0, 6-byte file handle, offset (big-endian dword), count
 *                 (big-endian word), data; lib/ncplib_i.h ConvertToNWfromDWORD: the 6-byte handle of a queue job file is
 *                 (JobFileHandle+1) as a little-endian word followed by JobFileHandle as a little-endian dword.
 * Login (continuation 19): pointprint_ncp_login.h; the plain-text login 23/20 is never used.
 * Packet signing (continuation 20): pointprint_ncp_sign.h; pp_ncpc_negotiate asks as ncpfs' signature level 1 (sign when the server requires it) and
 * the login starts the signatures. Not implemented: NetWare Directory Services, queue operator calls other than removing one's own job. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_NCP_IPX_H
#define CIUKI_POINTPRINT_NCP_IPX_H
#include "pointprint_ncp.h"
#include "pointprint_ncp_sign.h"

#define PP_IPX_PTYPE_SAP 4u
#define PP_IPX_PTYPE_NCP 0x11u
#define PP_IPX_SOCKET_NCP 0x0451u
#define PP_IPX_SOCKET_SAP 0x0452u
#define PP_SAP_FILE_SERVER 0x0004u
#define PP_NCPC_RETRIES 20u
#define PP_NCPC_TIMEOUT_MS 3000u
#define PP_NCPC_BODY 1024u            /* the largest request body this transport sends (a write carries at most PP_NCPC_CHUNK) */
#define PP_NCPC_CHUNK 512u            /* bytes of file data per write: IPX header 30 + NCP header 7 + write header 13 + 512 stays under 576 */
struct pp_ipx_addr { uint8_t network[4]; uint8_t node[6]; uint16_t socket; };   /* socket in host order */
struct pp_ipx_ops {
    void *ctx;
    int (*poll)(void *);             /* the initiating session is live and not cancelled: 0, else negative errno (may be NULL) */
    /* One datagram of IPX packet type `ptype` to `to` from this endpoint: 0, or a negative errno. */
    int (*send)(void *, const struct pp_ipx_addr *to, uint8_t ptype, const void *data, size_t n);
    /* One datagram received within timeout_ms: the byte count (> 0), 0 on timeout, or a negative errno. */
    int (*recv)(void *, struct pp_ipx_addr *from, void *buf, size_t cap, unsigned timeout_ms);
};
struct pp_sap_server { char name[49]; uint16_t type; struct pp_ipx_addr address; };
/* The nearest server of `type` (empty name), or the one called `name` (case-insensitive, 47 characters at most). The query
 * goes to the network broadcast address (network 0, node FF:FF:FF:FF:FF:FF, socket 0x0452); `attempts` queries of
 * `timeout_ms` each. 0, -ENOENT (no answer), -ECANCELED/-errno from poll or the transport. */
int pp_sap_find(const struct pp_ipx_ops *, uint16_t type, const char *name, unsigned attempts, unsigned timeout_ms, struct pp_sap_server *out);

struct pp_ncpc {
    const struct pp_ipx_ops *ops;
    struct pp_ipx_addr server;
    uint8_t sequence, task, completion, state;   /* completion/state: the last reply's completion code and connection state */
    uint16_t connection;
    unsigned retries, timeout_ms;
    unsigned open;
    unsigned buffer;              /* the negotiated NCP buffer size (0 before pp_ncpc_negotiate) */
    unsigned sign_wanted;         /* the server requires signatures (negotiated); they start with the login */
    unsigned sign_active;         /* every request carries a signature and every reply is checked */
    struct pp_ncp_sign sign;
};
/* Allocates a service connection slot on the server at `server` (its NCP socket 0x0451): retries/timeout_ms 0 take the ncpfs
 * defaults. 0 or a negative errno (-ETIMEDOUT after the retries, -EPROTO for a malformed reply, -EIO when the server
 * refuses, with completion set). */
int pp_ncpc_open(struct pp_ncpc *, const struct pp_ipx_ops *, const struct pp_ipx_addr *server, unsigned retries, unsigned timeout_ms);
/* One NCP request (function code + body) and its reply data (after the 8-byte header): the data length (>= 0) or a negative
 * errno: -ETIMEDOUT, -ECANCELED (poll), -EMSGSIZE (reply larger than cap), -EPROTO, -EIO for a non-zero completion code
 * (pp_ncpc.completion has it). Retransmissions reuse the sequence number. */
int pp_ncpc_call(struct pp_ncpc *, uint8_t function, const void *body, size_t n, uint8_t *reply, size_t cap);
void pp_ncpc_close(struct pp_ncpc *);   /* deallocates the slot (best effort) */
/* The pp_ncp_ops of this connection for function 23 (bindery and queue services): pp_ncp_read_value and the bindery readers
 * run over it. */
struct pp_ncp_ops pp_ncpc_bindery_ops(struct pp_ncpc *);

/* Function 73 request body (after the function code): reserved byte, handle, offset, count, data. Returns the body length or
 * -EINVAL / -ENOSPC. */
int pp_ncp_write_body(uint8_t *out, size_t cap, const uint8_t handle[6], uint32_t offset, const void *data, size_t count);
/* The 6-byte file handle of a created queue job (the reply of subfunction 121). */
void pp_ncp_job_handle(const struct pp_ncp_job_reply *, uint8_t handle[6]);
/* One print job: create the job in `queue_id`, write `data` in PP_NCPC_CHUNK pieces, close and start it. *job_number receives
 * the queue's job number (may be NULL). A failure after the job exists leaves it in the queue (removing it needs the queue
 * operator calls, not implemented): the error is returned and the job is never started. */
int pp_ncpc_send_job(struct pp_ncpc *, uint32_t queue_id, const char *description, const void *data, size_t n, uint32_t *job_number);
/* Removes a job (subfunction 128): 0 or the transport error / -EIO with c->completion. pp_ncpc_send_job calls it, with a short retry budget, for a
 * job it created and could not finish, so no unfinished job stays in the queue when the server is reachable. */
int pp_ncpc_remove_job(struct pp_ncpc *, uint32_t queue_id, uint32_t job_number);
/* Bindery login as ncp_login_object over the encrypted call order (get login key 23/23, get object ID 23/53, keyed login 23/24); `type` is the
 * object type (PP_NCP_USER), the name and password are upper-cased by the NetWare convention (the password inside pp_nw_login_proof, the name
 * by the caller if the server's bindery needs it: bindery names are case-insensitive). 0 (logged in; *expired = 1 when the server says the password
 * has expired, completion 0xDF), -ENOENT (unknown object), -EACCES (the server refused the proof), -EOPNOTSUPP (no encrypted login),
 * or the transport errors. The password is only read, the key and proof are wiped. */
int pp_ncpc_login(struct pp_ncpc *, uint16_t type, const char *name, const char *password, int *expired);
/* Continuation 21 (the credential cache, nwcred.h). What a successful login learned about the credential: the object ID and the 16-byte stored form of the
 * password (a password-equivalent for this server: handle as a secret and wipe). */
struct pp_nw_login_result { uint32_t object_id; uint8_t stored[16]; };
/* pp_ncpc_login that also returns the object ID and the stored form (cleared on a failure). */
int pp_ncpc_login_password(struct pp_ncpc *, uint16_t type, const char *name, const char *password, struct pp_nw_login_result *, int *expired);
/* The login with a cached stored form instead of a password. expected_id (0: unchecked) must equal the server's object ID for the name: a different one is
 * -ESTALE and nothing is sent (the cache entry belongs to another object, e.g. a reinstalled server). Otherwise as pp_ncpc_login. */
int pp_ncpc_login_stored(struct pp_ncpc *, uint16_t type, const char *name, uint32_t expected_id, const uint8_t stored[16], int *expired);
/* Round c26: Keyed Change Password (ncpfs ncp_change_login_passwd) on a connection that need not be logged in: the old password proves itself. The order is the login's: login key,
 * object ID, the change (pointprint_ncp_login.h). 0 and the object ID of the user (for the credential cache), -EOPNOTSUPP for a server without encrypted passwords (never sent in the
 * clear), -ENOENT for an unknown user, -EACCES when the server refuses (a wrong old password, a password it does not accept: too short, not unique, restricted), -EINVAL, -ENAMETOOLONG,
 * the transport's errors. The caller's passwords are the caller's to wipe. */
int pp_ncpc_change_password(struct pp_ncpc *, uint16_t type, const char *name, const char *old_password, const char *new_password, uint32_t *object_id);
/* Size and signature negotiation (function 0x61; 0x21 for a server without it), ncpfs' signature level 1: asked without signatures first, and with
 * them when the server's answer says it requires them. Run it after pp_ncpc_open and before the login. *signing (may be NULL) is 1 when signatures
 * were negotiated: the login then starts them. 0, -EPROTO (the server's answer conflicts with its own request or the buffer is under 512 bytes), or the
 * transport errors. A server that answers neither 0x61 nor 0x21 keeps the default buffer without signatures. */
int pp_ncpc_negotiate(struct pp_ncpc *, int *signing);
/* Logout (function 25); best effort callers ignore the result. */
int pp_ncpc_logout(struct pp_ncpc *);
#endif
