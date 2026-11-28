/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 20: see netprint_netware.h. */
#include "netprint_netware.h"
#include "pointprint_ipx_sock.h"
#include "pointprint_ncp_login.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct nw_slot {
    int used;
    const struct cp_netware_env *env;
    struct pp_ipx_ops ops, inner;     /* ops: what the NCP layer sees (the worker's stop test added); inner: the endpoint's own */
    void *endpoint;
    struct pp_ncpc c;
    uint32_t queue_id, job, offset;
    uint8_t handle[6];
    unsigned job_open, logged_in;
};
static struct nw_slot slots[CP_NETWARE_SLOTS];

/* A negative transport error, or the NetWare completion code of a refused call, as an errno (netprint.c treats every failure as "keep the job
 * offline and retry", so the value is for the log and the Printers status). Completion codes: Novell's queue services (0xD0..0xDB) and
 * the bindery (0xFC no such object), as used by ncpfs (include/ncp/ncplib.h NWE_/ERR_ names). */
static int nw_errno(int e, unsigned completion)
{
    if (e != -EIO) return e < 0 ? -e : EIO;
    switch (completion) {
    case 0xd1: case 0xfc: return ENOENT;        /* no such queue / no such object */
    case 0xd3: case 0xd6: return EACCES;        /* no queue rights, no job rights */
    case 0xd4: return ENOSPC;                   /* queue full */
    case 0xd2: case 0xd7: case 0xd8: case 0xda: return EAGAIN;   /* no queue server, servicing, not active, halted */
    default: return EIO;
    }
}
/* The endpoint behind a trampoline so that one stop test of the worker ends the waits of every connection. */
static int tr_poll(void *v)
{
    struct nw_slot *s = v;
    if (s->env->poll) { int p = s->env->poll(s->env->ctx); if (p) return p; }
    return s->inner.poll ? s->inner.poll(s->inner.ctx) : 0;
}
static int tr_send(void *v, const struct pp_ipx_addr *to, uint8_t ptype, const void *data, size_t n)
{ struct nw_slot *s = v; return s->inner.send(s->inner.ctx, to, ptype, data, n); }
static int tr_recv(void *v, struct pp_ipx_addr *from, void *buf, size_t cap, unsigned timeout_ms)
{ struct nw_slot *s = v; return s->inner.recv(s->inner.ctx, from, buf, cap, timeout_ms); }
static void release(struct nw_slot *s, const struct cp_netware_env *env, int polite)
{
    if (polite && s->c.open) {
        s->c.retries = 2;                       /* best effort: a dead server costs two sends, not the whole budget */
        if (s->job_open) (void)pp_ncpc_remove_job(&s->c, s->queue_id, s->job);
        if (s->logged_in) (void)pp_ncpc_logout(&s->c);
    }
    if (polite) pp_ncpc_close(&s->c);                        /* a lost connection has nothing to say to its server */
    else s->c.open = 0;
    if (s->endpoint && env->ipx_close) env->ipx_close(env->ctx, s->endpoint);
    memset(s, 0, sizeof(*s));
}
static int parse_target(const char *target, char *server, char *queue)
{
    if (!target || (target[0] != '\\' && target[0] != '/') || target[1] != target[0]) return -1;
    const char *p = target + 2, *e = p;
    while (*e && *e != '\\' && *e != '/') e++;
    size_t sl = (size_t)(e - p);
    if (!sl || sl > PP_NCP_LOGIN_NAME || !*e) return -1;
    const char *q = e + 1, *qe = q;
    while (*qe && *qe != '\\' && *qe != '/') qe++;
    size_t ql = (size_t)(qe - q);
    if (!ql || ql > PP_NCP_LOGIN_NAME || *qe) return -1;
    memcpy(server, p, sl); server[sl] = 0; memcpy(queue, q, ql); queue[ql] = 0;
    return 0;
}
static struct nw_slot *by_handle(int h)
{
    if (h < CP_NETWARE_BASE || h >= CP_NETWARE_BASE + (int)CP_NETWARE_SLOTS) return NULL;
    struct nw_slot *s = &slots[h - CP_NETWARE_BASE];
    return s->used ? s : NULL;
}
static int nw_open(void *ctx, const char *target)
{
    const struct cp_netware_env *env = ctx;
    char server[PP_NCP_LOGIN_NAME + 1], queue[PP_NCP_LOGIN_NAME + 1];
    if (!env || !env->ipx_open || parse_target(target, server, queue)) { errno = EINVAL; return -1; }
    struct nw_slot *s = NULL;
    for (unsigned i = 0; i < CP_NETWARE_SLOTS && !s; i++) if (!slots[i].used) s = &slots[i];
    if (!s) { errno = EBUSY; return -1; }
    memset(s, 0, sizeof(*s));
    s->used = 1;
    s->env = env;
    int e = env->ipx_open(env->ctx, &s->inner, &s->endpoint);
    if (e) { memset(s, 0, sizeof(*s)); errno = -e; return -1; }
    if (!s->inner.send || !s->inner.recv) { release(s, env, 0); errno = EINVAL; return -1; }
    s->ops = (struct pp_ipx_ops){ s, tr_poll, tr_send, tr_recv };
    /* the server: its SAP answer (the name is the NetWare server's, upper-cased on the wire) */
    struct pp_sap_server found;
    e = pp_sap_find(&s->ops, PP_SAP_FILE_SERVER, server, env->sap_attempts ? env->sap_attempts : CP_NETWARE_SAP_ATTEMPTS,
                    env->sap_timeout_ms ? env->sap_timeout_ms : CP_NETWARE_SAP_TIMEOUT_MS, &found);
    if (!e) e = pp_ncpc_open(&s->c, &s->ops, &found.address, env->ncp_retries ? env->ncp_retries : CP_NETWARE_NCP_RETRIES,
                                  env->ncp_timeout_ms ? env->ncp_timeout_ms : CP_NETWARE_NCP_TIMEOUT_MS);
    if (!e) { int signing = 0; e = pp_ncpc_negotiate(&s->c, &signing); }
    if (!e) {
        char user[PP_NCP_LOGIN_NAME + 1], password[PP_NW_PASSWORD + 1];
        memset(user, 0, sizeof(user)); memset(password, 0, sizeof(password));
        int have = env->credentials ? env->credentials(env->ctx, server, user, sizeof(user), password, sizeof(password)) : -ENOENT;
        if (have && have != -ENOENT) e = have;
        else {
            if (have) { strcpy(user, CP_NETWARE_GUEST); password[0] = 0; }
            int expired = 0;
            e = pp_ncpc_login(&s->c, PP_NCP_USER, user, password, &expired);
            if (!e) s->logged_in = 1;
        }
        memset(password, 0, sizeof(password));
    }
    uint8_t body[PP_NCPC_BODY], reply[PP_NCP_JOB_REPLY + 64];
    if (!e) {                                              /* the queue, by name */
        int len = pp_ncp_get_object_id(body, sizeof(body), PP_NCP_PQUEUE, queue);
        int got = len < 0 ? len : pp_ncpc_call(&s->c, PP_NCP_FUNCTION, body, (size_t)len, reply, sizeof(reply));
        struct pp_ncp_object object;
        e = got < 0 ? got : pp_ncp_parse_object_id(reply, (size_t)got, &object);
        if (!e) s->queue_id = object.id;
    }
    if (!e) {                                              /* the job and its file */
        struct pp_ncp_job job; memset(&job, 0, sizeof(job));
        strcpy(job.description, "CiukiOS");
        int len = pp_ncp_create_job(body, sizeof(body), s->queue_id, &job);
        int got = len < 0 ? len : pp_ncpc_call(&s->c, PP_NCP_FUNCTION, body, (size_t)len, reply, sizeof(reply));
        struct pp_ncp_job_reply jr;
        e = got < 0 ? got : pp_ncp_parse_create_job(reply, (size_t)got, &jr);
        if (!e) { s->job = jr.job_number; pp_ncp_job_handle(&jr, s->handle); s->job_open = 1; }
    }
    if (e) {
        int err = nw_errno(e, s->c.completion);
        release(s, env, 1);
        errno = err; return -1;
    }
    return CP_NETWARE_BASE + (int)(s - slots);
}
static int nw_write(void *ctx, int h, const void *data, size_t n)
{
    (void)ctx;
    struct nw_slot *s = by_handle(h);
    if (!s || !s->job_open || (n && !data)) { errno = EBADF; return -1; }
    uint8_t body[PP_NCPC_BODY], reply[16];
    size_t done = 0;
    while (done < n) {
        size_t chunk = n - done > PP_NCPC_CHUNK ? PP_NCPC_CHUNK : n - done;
        int len = pp_ncp_write_body(body, sizeof(body), s->handle, s->offset, (const uint8_t *)data + done, chunk);
        int got = len < 0 ? len : pp_ncpc_call(&s->c, 73, body, (size_t)len, reply, sizeof(reply));
        if (got < 0) {
            if (done) break;                                /* the acknowledged part is reported; the next call meets the error again */
            errno = nw_errno(got, s->c.completion); return -1;
        }
        s->offset += (uint32_t)chunk; done += chunk;
    }
    return (int)done;
}
static int nw_close(void *ctx, int h)
{
    const struct cp_netware_env *env = ctx;
    struct nw_slot *s = by_handle(h);
    if (!s) { errno = EBADF; return -1; }
    uint8_t body[PP_NCPC_BODY], reply[16];
    int len = pp_ncp_close_job(body, sizeof(body), s->queue_id, s->job);
    int got = len < 0 ? len : pp_ncpc_call(&s->c, PP_NCP_FUNCTION, body, (size_t)len, reply, sizeof(reply));
    if (got < 0) {
        /* the job may or may not have started: take it out if it can still be taken (the spooler resends the copy from byte 0) */
        int err = nw_errno(got, s->c.completion);
        release(s, env, 1);
        errno = err; return -1;
    }
    s->job_open = 0;                                       /* started: it is the server's now */
    release(s, env, 1);
    return 0;
}
static void nw_abort(void *ctx, int h, const char *target, int lost)
{
    (void)target;
    const struct cp_netware_env *env = ctx;
    struct nw_slot *s = by_handle(h);
    if (s) release(s, env, !lost);
}
static struct cp_net_backend nw_backend;
const struct cp_net_backend *cp_netware_backend(const struct cp_netware_env *env)
{
    nw_backend = (struct cp_net_backend){ (void *)env, nw_open, nw_write, nw_close, nw_abort };
    return &nw_backend;
}

/* ---- the chain ---- */
static const struct cp_net_backend *chain_first;
static const struct cp_netware_env *chain_env;
static struct cp_net_backend chain_backend;
static int not_an_smb_server(int e)
{
    switch (e) {
    case ENOENT: case ENODEV: case ENXIO: case EHOSTUNREACH: case ENETUNREACH: case EADDRNOTAVAIL: return 1;
    default: return 0;
    }
}
static int chain_open(void *ctx, const char *target)
{
    (void)ctx;
    int smb_errno = ENETDOWN;
    if (chain_first) {
        int h = chain_first->open(chain_first->ctx, target);
        if (h >= 0) return h;
        smb_errno = errno ? errno : EIO;
        if (!not_an_smb_server(smb_errno)) { errno = smb_errno; return -1; }
    }
    int h = nw_open((void *)chain_env, target);
    if (h >= 0) return h;
    /* neither provider has it: the reason of the first one that knew a server, else NetWare's */
    if (chain_first && errno == ENOENT) errno = smb_errno;
    return -1;
}
static int chain_write(void *ctx, int h, const void *data, size_t n)
{
    if (h >= CP_NETWARE_BASE) return nw_write(ctx, h, data, n);
    if (!chain_first) { errno = EBADF; return -1; }
    return chain_first->write(chain_first->ctx, h, data, n);
}
static int chain_close(void *ctx, int h)
{
    (void)ctx;
    if (h >= CP_NETWARE_BASE) return nw_close((void *)chain_env, h);
    if (!chain_first) { errno = EBADF; return -1; }
    return chain_first->close(chain_first->ctx, h);
}
static void chain_abort(void *ctx, int h, const char *target, int lost)
{
    (void)ctx;
    if (h >= CP_NETWARE_BASE) nw_abort((void *)chain_env, h, target, lost);
    else if (chain_first) chain_first->abort(chain_first->ctx, h, target, lost);
}
const struct cp_net_backend *cp_netware_chain(const struct cp_net_backend *first, const struct cp_netware_env *env)
{
    chain_first = first; chain_env = env;
    chain_backend = (struct cp_net_backend){ NULL, chain_open, chain_write, chain_close, chain_abort };
    return &chain_backend;
}

/* ---- the production environment ---- */
struct native_endpoint { struct pp_ipx_sock sock; };
static int native_open(void *ctx, struct pp_ipx_ops *ops, void **endpoint)
{
    (void)ctx;
    struct native_endpoint *p = calloc(1, sizeof(*p));
    if (!p) return -ENOMEM;
    int e = pp_ipx_sock_open(&p->sock, NULL, NULL, NULL);
    if (e) { free(p); return e; }
    *ops = pp_ipx_sock_ops(&p->sock);
    *endpoint = p;
    return 0;
}
static void native_close(void *ctx, void *endpoint)
{
    (void)ctx;
    struct native_endpoint *p = endpoint;
    pp_ipx_sock_close(&p->sock);
    free(p);
}
static const struct cp_netware_env native_env = { NULL, native_open, native_close, NULL, NULL, 0, 0, 0, 0 };
const struct cp_netware_env *cp_netware_native_env(void) { return &native_env; }
int cp_netware_install(void)
{
    cp_network_backend(cp_netware_chain(cp_network_backend_current(), &native_env));
    return 0;
}
