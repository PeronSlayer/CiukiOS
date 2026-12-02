/* NetWare print transport over IPX. See pointprint_ncp_ipx.h. SPDX-License-Identifier: MIT */
#include "pointprint_ncp_ipx.h"
#include "pointprint_ncp_login.h"
#include <errno.h>
#include <string.h>

static void put16hl(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static unsigned get16hl(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
/* ---- SAP ---- */
int pp_sap_find(const struct pp_ipx_ops *ops, uint16_t type, const char *name, unsigned attempts, unsigned timeout_ms, struct pp_sap_server *out)
{
    if (!ops || !ops->send || !ops->recv || !out || !attempts || !timeout_ms) return -EINVAL;
    memset(out, 0, sizeof(*out));
    size_t ln = name ? strnlen(name, 64) : 0;
    if (ln > 47) return -ENAMETOOLONG;
    for (size_t i = 0; i < ln; i++) if ((unsigned char)name[i] < 33 || (unsigned char)name[i] > 126) return -EINVAL;
    uint8_t q[60]; memset(q, 0, sizeof(q));
    size_t sendlen; unsigned expected;
    if (!ln) { put16hl(q, 0x0003); sendlen = 4; expected = 0x0004; }
    else {
        put16hl(q, 0x000e); sendlen = 60; expected = 0x000f;
        for (size_t i = 0; i < ln; i++) q[4 + i] = (uint8_t)upper((unsigned char)name[i]);
        memset(q + 52, 0xff, 8);
    }
    put16hl(q + 2, type);
    struct pp_ipx_addr to = {{0, 0, 0, 0}, {0xff, 0xff, 0xff, 0xff, 0xff, 0xff}, PP_IPX_SOCKET_SAP};
    for (unsigned a = 0; a < attempts; a++) {
        if (ops->poll) { int p = ops->poll(ops->ctx); if (p) return p > 0 ? -EPROTO : p; }
        int e = ops->send(ops->ctx, &to, PP_IPX_PTYPE_SAP, q, sendlen);
        if (e) return e;
        for (;;) {   /* answers until the timeout: others on the wire are skipped */
            uint8_t r[576]; struct pp_ipx_addr from;
            int got = ops->recv(ops->ctx, &from, r, sizeof(r), timeout_ms);
            if (got < 0) return got;
            if (!got) break;
            if (got < 66 || get16hl(r) != expected) continue;
            for (size_t off = 2; off + 64 <= (size_t)got; off += 64) {
                const uint8_t *s = r + off;
                if (get16hl(s) != type) continue;
                char entry[49]; memcpy(entry, s + 2, 48); entry[48] = 0;
                size_t k = 0; while (k < 48 && entry[k]) k++;
                if (entry[k] != 0 || k == 0) continue;          /* the name field must hold a NUL-terminated name */
                int match = 1;
                if (ln) { if (k != ln) match = 0; else for (size_t i = 0; i < k; i++) if (upper((unsigned char)entry[i]) != upper((unsigned char)name[i])) match = 0; }
                if (!match) continue;
                memcpy(out->name, entry, k + 1); out->type = type;
                memcpy(out->address.network, s + 50, 4); memcpy(out->address.node, s + 54, 6); out->address.socket = (uint16_t)get16hl(s + 60);
                return 0;
            }
        }
    }
    return -ENOENT;
}
/* ---- NCP service connection ---- */
#define T_ALLOC 0x1111u
#define T_REQUEST 0x2222u
#define T_DEALLOC 0x5555u
#define T_REPLY 0x3333u
static int roundtrip(struct pp_ncpc *c, unsigned type, uint8_t function, const void *body, size_t n, uint8_t *reply, size_t cap)
{
    if (n > PP_NCPC_BODY) return -EMSGSIZE;
    uint8_t pkt[7 + PP_NCPC_BODY + PP_NCP_SIGN_LEN];
    put16hl(pkt, type); pkt[2] = c->sequence; pkt[3] = (uint8_t)c->connection; pkt[4] = c->task; pkt[5] = (uint8_t)(c->connection >> 8); pkt[6] = function;
    if (n) memcpy(pkt + 7, body, n);
    size_t sendlen = 7 + n;
    /* ncpfs do_ncp_call: signed once (the running value moves once per call), retransmissions repeat the same bytes; the slot request precedes
     * the login and is never signed, the slot release is */
    if (c->sign_active && type != T_ALLOC) {
        pp_ncp_sign_request(&c->sign, pkt + 6, 1 + n, (uint32_t)(7 + n), pkt + sendlen);
        sendlen += PP_NCP_SIGN_LEN;
    }
    uint8_t in[8 + 1024 + 64];
    for (unsigned attempt = 0; attempt < c->retries; attempt++) {
        /* a request is polled by pp_ncpc_call before its sequence number and signature are spent (a cancellation then leaves the connection in
         * step with the server); the later attempts and the slot packets are polled here */
        if ((attempt || type != T_REQUEST) && c->ops->poll) { int p = c->ops->poll(c->ops->ctx); if (p) return p > 0 ? -EPROTO : p; }
        int e = c->ops->send(c->ops->ctx, &c->server, PP_IPX_PTYPE_NCP, pkt, sendlen);
        if (e) return e;
        /* ncpfs re_select: a reply that does not belong to this request is dropped without using a retry, and waiting
         * continues for the rest of the interval */
        for (unsigned left = c->timeout_ms; left;) {
            struct pp_ipx_addr from;
            int got = c->ops->recv(c->ops->ctx, &from, in, sizeof(in), left);
            if (got < 0) return got;
            if (!got) break;
            if (got < 8 || get16hl(in) != T_REPLY) continue;                       /* also the 0x9999 positive acknowledgement */
            unsigned conn = in[3] | (unsigned)in[5] << 8;
            if (type != T_ALLOC && (in[2] != c->sequence || conn != c->connection)) continue;
            if (c->sign_active && type == T_REQUEST) {
                /* the last eight bytes are the signature over the packet before them; a reply that does not verify is somebody else's
                 * (ncpfs: re_select, no retry consumed). The slot release's reply is not checked. */
                if (got < 8 + (int)PP_NCP_SIGN_LEN) continue;
                size_t len = (size_t)got - PP_NCP_SIGN_LEN;
                if (pp_ncp_sign_verify(&c->sign, in + 6, len - 6, (uint32_t)len, in + len)) continue;
                got = (int)len;
            }
            c->completion = in[6]; c->state = in[7];
            if (type == T_ALLOC) c->connection = (uint16_t)conn;
            if (c->completion) return -EIO;
            size_t data = (size_t)got - 8;
            if (data > cap) return -EMSGSIZE;
            if (data) memcpy(reply, in + 8, data);
            return (int)data;
        }
    }
    return -ETIMEDOUT;
}
int pp_ncpc_open(struct pp_ncpc *c, const struct pp_ipx_ops *ops, const struct pp_ipx_addr *server, unsigned retries, unsigned timeout_ms)
{
    if (!c || !ops || !ops->send || !ops->recv || !server) return -EINVAL;
    memset(c, 0, sizeof(*c));
    c->ops = ops; c->server = *server; c->server.socket = c->server.socket ? c->server.socket : PP_IPX_SOCKET_NCP;
    c->retries = retries ? retries : PP_NCPC_RETRIES; c->timeout_ms = timeout_ms ? timeout_ms : PP_NCPC_TIMEOUT_MS;
    c->connection = 0xffff; c->task = 1; c->sequence = 1;     /* ncpfs: sequence 0, incremented by the call */
    uint8_t reply[8];
    /* ncpfs sends the slot request as the six header bytes and one zero payload byte (the place of the function byte): the
     * reply is not checked for sequence or connection (ncp_finish_connect), its connection number is taken */
    int e = roundtrip(c, T_ALLOC, 0, NULL, 0, reply, sizeof(reply));
    if (e < 0) { c->open = 0; return e; }
    c->sequence = 0; c->open = 1;
    return 0;
}
int pp_ncpc_call(struct pp_ncpc *c, uint8_t function, const void *body, size_t n, uint8_t *reply, size_t cap)
{
    if (!c || !c->open || (n && !body) || (cap && !reply)) return -EINVAL;
    if (c->ops->poll) { int p = c->ops->poll(c->ops->ctx); if (p) return p > 0 ? -EPROTO : p; }
    c->sequence = (uint8_t)(c->sequence + 1);
    return roundtrip(c, T_REQUEST, function, body, n, reply, cap);
}
void pp_ncpc_close(struct pp_ncpc *c)
{
    if (!c || !c->open) return;
    uint8_t reply[8];
    c->sequence = (uint8_t)(c->sequence + 1);
    c->retries = 2;                                         /* best effort: the server drops an idle slot itself */
    (void)roundtrip(c, T_DEALLOC, 0, NULL, 0, reply, sizeof(reply));
    c->open = 0;
}
static int bindery_call(void *v, const uint8_t *body, size_t n, uint8_t *reply, size_t cap)
{ return pp_ncpc_call(v, PP_NCP_FUNCTION, body, n, reply, cap); }
static int bindery_poll(void *v) { struct pp_ncpc *c = v; return c->ops->poll ? c->ops->poll(c->ops->ctx) : 0; }
struct pp_ncp_ops pp_ncpc_bindery_ops(struct pp_ncpc *c)
{ return (struct pp_ncp_ops){c, bindery_poll, bindery_call}; }
/* ---- queue job file ---- */
int pp_ncp_write_body(uint8_t *out, size_t cap, const uint8_t handle[6], uint32_t offset, const void *data, size_t count)
{
    if (!out || !handle || (count && !data) || count > 0xffffu) return -EINVAL;
    if (cap < 13 + count) return -ENOSPC;
    out[0] = 0; memcpy(out + 1, handle, 6);
    out[7] = (uint8_t)(offset >> 24); out[8] = (uint8_t)(offset >> 16); out[9] = (uint8_t)(offset >> 8); out[10] = (uint8_t)offset;
    out[11] = (uint8_t)(count >> 8); out[12] = (uint8_t)count;
    if (count) memcpy(out + 13, data, count);
    return (int)(13 + count);
}
void pp_ncp_job_handle(const struct pp_ncp_job_reply *r, uint8_t handle[6])
{
    uint32_t sfd = r->file_handle_raw[0] | (uint32_t)r->file_handle_raw[1] << 8 | (uint32_t)r->file_handle_raw[2] << 16 | (uint32_t)r->file_handle_raw[3] << 24;
    uint32_t word = sfd + 1;
    handle[0] = (uint8_t)word; handle[1] = (uint8_t)(word >> 8);
    handle[2] = (uint8_t)sfd; handle[3] = (uint8_t)(sfd >> 8); handle[4] = (uint8_t)(sfd >> 16); handle[5] = (uint8_t)(sfd >> 24);
}
int pp_ncpc_remove_job(struct pp_ncpc *c, uint32_t queue_id, uint32_t job_number)
{
    if (!c || !c->open) return -EINVAL;
    uint8_t body[16], reply[8];
    int len = pp_ncp_remove_job(body, sizeof(body), queue_id, job_number);
    if (len < 0) return len;
    int got = pp_ncpc_call(c, PP_NCP_FUNCTION, body, (size_t)len, reply, sizeof(reply));
    return got < 0 ? got : 0;
}
/* A job that exists but could not be completed is taken out of the queue (best effort: two sends, as the slot release, because
 * the failure may be a dead server) and the first error stays the result. */
static int send_failed(struct pp_ncpc *c, uint32_t queue_id, uint32_t job_number, int error)
{
    unsigned retries = c->retries;
    const uint8_t completion = c->completion, state = c->state;      /* the caller sees the failure that ended the job, not the removal's reply */
    c->retries = 2;
    (void)pp_ncpc_remove_job(c, queue_id, job_number);
    c->retries = retries; c->completion = completion; c->state = state;
    return error;
}
int pp_ncpc_send_job(struct pp_ncpc *c, uint32_t queue_id, const char *description, const void *data, size_t n, uint32_t *job_number)
{
    if (!c || !c->open || !queue_id || (n && !data) || n > 0x7fffffffu) return -EINVAL;
    if (job_number) *job_number = 0;
    struct pp_ncp_job job; memset(&job, 0, sizeof(job));
    if (description) { size_t l = strnlen(description, PP_NCP_JOB_DESCRIPTION); if (l >= PP_NCP_JOB_DESCRIPTION) return -ENAMETOOLONG; memcpy(job.description, description, l); }
    uint8_t body[PP_NCPC_BODY], reply[PP_NCP_JOB_REPLY + 64];
    int len = pp_ncp_create_job(body, sizeof(body), queue_id, &job);
    if (len < 0) return len;
    int got = pp_ncpc_call(c, PP_NCP_FUNCTION, body, (size_t)len, reply, sizeof(reply));
    struct pp_ncp_job_reply r;
    int e = got < 0 ? got : pp_ncp_parse_create_job(reply, (size_t)got, &r);
    if (e) return e;
    uint8_t handle[6]; pp_ncp_job_handle(&r, handle);
    for (size_t at = 0; at < n;) {
        size_t chunk = n - at > PP_NCPC_CHUNK ? PP_NCPC_CHUNK : n - at;
        len = pp_ncp_write_body(body, sizeof(body), handle, (uint32_t)at, (const uint8_t *)data + at, chunk);
        if (len < 0) return send_failed(c, queue_id, r.job_number, len);
        got = pp_ncpc_call(c, 73, body, (size_t)len, reply, sizeof(reply));
        if (got < 0) return send_failed(c, queue_id, r.job_number, got);
        at += chunk;
    }
    len = pp_ncp_close_job(body, sizeof(body), queue_id, r.job_number);
    if (len < 0) return send_failed(c, queue_id, r.job_number, len);
    got = pp_ncpc_call(c, PP_NCP_FUNCTION, body, (size_t)len, reply, sizeof(reply));
    if (got < 0) return send_failed(c, queue_id, r.job_number, got);
    if (job_number) *job_number = r.job_number;
    return 0;
}
/* ---- login (continuation 19) ---- */
/* The login of both entry points: `password` (the stored form is derived once the object ID is known) or `stored_in` (the 16-byte form of the credential
 * cache; `expected_id` non-zero must equal the server's object ID, else -ESTALE: the cached credential belongs to another object and is never sent). */
static int login_core(struct pp_ncpc *c, uint16_t type, const char *name, const char *password, const uint8_t *stored_in, uint32_t expected_id,
                      struct pp_nw_login_result *result, int *expired)
{
    if (expired) *expired = 0;
    if (result) memset(result, 0, sizeof(*result));
    if (!c || !c->open || !name || (!password && !stored_in)) return -EINVAL;
    uint8_t body[PP_NCPC_BODY], reply[PP_NCP_BODY], key[8], stored[16];
    struct pp_ncp_object user;
    /* the order of ncp_login_object: the login key, then the object ID, then the keyed login */
    int len = pp_ncp_login_key_body(body, sizeof(body));
    int got = len < 0 ? len : pp_ncpc_call(c, PP_NCP_FUNCTION, body, (size_t)len, reply, sizeof(reply));
    if (got < 0) return got == -EIO ? -EOPNOTSUPP : got;   /* a server without encrypted login: never retried in plain text */
    int e = pp_ncp_parse_login_key(reply, (size_t)got, key);
    if (e) return e;
    len = pp_ncp_get_object_id(body, sizeof(body), type, name);
    got = len < 0 ? len : pp_ncpc_call(c, PP_NCP_FUNCTION, body, (size_t)len, reply, sizeof(reply));
    if (got < 0) return got == -EIO ? -ENOENT : got;
    e = pp_ncp_parse_object_id(reply, (size_t)got, &user);
    if (e) return e;
    if (stored_in) {
        if (expected_id && expected_id != user.id) { memset(key, 0, sizeof(key)); return -ESTALE; }
        memcpy(stored, stored_in, sizeof(stored));
    } else {
        e = pp_nw_password_stored(user.id, password, stored);
        if (e) return e;
    }
    len = pp_ncp_keyed_login_body_stored(body, sizeof(body), type, name, key, stored);
    if (len < 0) { memset(body, 0, sizeof(body)); memset(stored, 0, sizeof(stored)); return len; }
    got = pp_ncpc_call(c, PP_NCP_FUNCTION, body, (size_t)len, reply, sizeof(reply));
    memset(body, 0, sizeof(body));
    int logged_in = got >= 0 || (got == -EIO && c->completion == PP_NCP_PASSWORD_EXPIRED);
    if (logged_in && c->sign_wanted) {
        /* ncp_login_encrypted: sign_init over the shuffled password and the login key, started after a successful or expired login */
        uint8_t root[8];
        pp_nw_sign_root(stored, key, root);
        pp_ncp_sign_start(&c->sign, root); c->sign_active = 1;
        memset(root, 0, sizeof(root));
    }
    if (logged_in && result) { result->object_id = user.id; memcpy(result->stored, stored, sizeof(stored)); }
    memset(stored, 0, sizeof(stored)); memset(key, 0, sizeof(key));
    if (got == -EIO && c->completion == PP_NCP_PASSWORD_EXPIRED) { if (expired) *expired = 1; return 0; }   /* logged in, password expired */
    if (got == -EIO) return -EACCES;                          /* bad password, disabled account, intruder lock, time restriction */
    return got < 0 ? got : 0;
}
int pp_ncpc_login(struct pp_ncpc *c, uint16_t type, const char *name, const char *password, int *expired)
{ return login_core(c, type, name, password, NULL, 0, NULL, expired); }
int pp_ncpc_login_password(struct pp_ncpc *c, uint16_t type, const char *name, const char *password, struct pp_nw_login_result *result, int *expired)
{ return login_core(c, type, name, password, NULL, 0, result, expired); }
int pp_ncpc_login_stored(struct pp_ncpc *c, uint16_t type, const char *name, uint32_t expected_id, const uint8_t stored[16], int *expired)
{ if (!stored) return -EINVAL; return login_core(c, type, name, NULL, stored, expected_id, NULL, expired); }
int pp_ncpc_change_password(struct pp_ncpc *c, uint16_t type, const char *name, const char *old_password, const char *new_password, uint32_t *object_id)
{
    if (object_id) *object_id = 0;
    if (!c || !c->open || !name || !old_password || !new_password) return -EINVAL;
    uint8_t body[PP_NCPC_BODY], reply[PP_NCP_BODY], key[8];
    struct pp_ncp_object user;
    int len = pp_ncp_login_key_body(body, sizeof(body));
    int got = len < 0 ? len : pp_ncpc_call(c, PP_NCP_FUNCTION, body, (size_t)len, reply, sizeof(reply));
    if (got < 0) return got == -EIO ? -EOPNOTSUPP : got;
    int e = pp_ncp_parse_login_key(reply, (size_t)got, key);
    if (e) return e;
    len = pp_ncp_get_object_id(body, sizeof(body), type, name);
    got = len < 0 ? len : pp_ncpc_call(c, PP_NCP_FUNCTION, body, (size_t)len, reply, sizeof(reply));
    if (got < 0) { memset(key, 0, sizeof(key)); return got == -EIO ? -ENOENT : got; }
    e = pp_ncp_parse_object_id(reply, (size_t)got, &user);
    if (e) { memset(key, 0, sizeof(key)); return e; }
    len = pp_ncp_change_password_body(body, sizeof(body), type, name, user.id, key, old_password, new_password);
    memset(key, 0, sizeof(key));
    if (len < 0) { memset(body, 0, sizeof(body)); return len; }
    got = pp_ncpc_call(c, PP_NCP_FUNCTION, body, (size_t)len, reply, sizeof(reply));
    memset(body, 0, sizeof(body));
    if (got == -EIO) return c->completion == 0xfc ? -ENOENT : -EACCES;
    if (got < 0) return got;
    if (object_id) *object_id = user.id;
    return 0;
}
int pp_ncpc_negotiate(struct pp_ncpc *c, int *signing)
{
    if (signing) *signing = 0;
    if (!c || !c->open) return -EINVAL;
    uint8_t body[8], reply[16];
    unsigned size = 0, options = 0;
    int want = 0;
    for (unsigned round = 0; round < 2; round++) {
        int len = pp_ncp_negotiate_body(body, sizeof(body), PP_NCP_BUFFER, want);
        if (len < 0) return len;
        int got = pp_ncpc_call(c, PP_NCP_NEGOTIATE, body, (size_t)len, reply, sizeof(reply));
        if (got == -EIO && !round) {
            /* a server without 0x61: ncp_negotiate_buffersize (function 0x21: the size, big-endian), no signatures */
            body[0] = (uint8_t)(PP_NCP_BUFFER >> 8); body[1] = (uint8_t)PP_NCP_BUFFER;
            got = pp_ncpc_call(c, PP_NCP_NEGOTIATE_LEGACY, body, 2, reply, sizeof(reply));
            if (got == -EIO) return 0;                      /* no negotiation at all: the default buffer, no signatures */
            if (got < 0) return got;
            if (got < 2) return -EMSGSIZE;
            size = (unsigned)reply[0] << 8 | reply[1]; if (size > PP_NCP_BUFFER) size = PP_NCP_BUFFER;
            if (size < 512) return -EPROTO;
            c->buffer = size; c->sign_wanted = 0;
            return 0;
        }
        if (got < 0) return got;
        int e = pp_ncp_parse_negotiate(reply, (size_t)got, PP_NCP_BUFFER, &size, &options);
        if (e) return e;
        if (size < 512) return -EPROTO;                    /* ncpfs: NWE_REQUESTER_FAILURE */
        if (((options & PP_NCP_SIGN_OPTION) != 0) == want) break;
        if (round) return -EPROTO;                         /* asked again with signatures and the server still disagrees: a level conflict */
        want = (options & PP_NCP_SIGN_OPTION) != 0;        /* level 1: the server requires them, so ask with them */
    }
    c->buffer = size; c->sign_wanted = (options & PP_NCP_SIGN_OPTION) != 0;
    if (signing) *signing = (int)c->sign_wanted;
    return 0;
}
int pp_ncpc_logout(struct pp_ncpc *c)
{
    if (!c || !c->open) return -EINVAL;
    uint8_t reply[8];
    int got = pp_ncpc_call(c, 25, NULL, 0, reply, sizeof(reply));   /* ncplib.c NWLogoutFromFileServer: function 25, no body */
    return got < 0 ? got : 0;
}
