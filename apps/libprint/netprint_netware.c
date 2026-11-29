/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 20: see netprint_netware.h. */
#include "netprint_netware.h"
#include "pointprint_ipx_sock.h"
#include "pointprint_ncp_login.h"
#include "netprint_nds.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#if defined(__i386__)
#include <ciuki/entropy.h>
#endif

struct nw_slot {
    int used;
    const struct cp_netware_env *env;
    struct pp_ipx_ops ops, inner;     /* ops: what the NCP layer sees (the worker's stop test added); inner: the endpoint's own */
    void *endpoint;
    struct pp_ncpc c;
    uint32_t queue_id, job, offset;
    uint8_t handle[6];
    unsigned job_open, logged_in;
    unsigned nds;                     /* round c25: the connection is authenticated to the NDS tree (not just logged in to the bindery) */
    struct pp_nds_config nds_cfg;     /* ... and this is the name context its queue names resolve in */
};
static struct nw_slot slots[CP_NETWARE_SLOTS];
static pthread_mutex_t slot_lock = PTHREAD_MUTEX_INITIALIZER;     /* the async adapter opens connections from several threads */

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
    pthread_mutex_lock(&slot_lock);
    memset(s, 0, sizeof(*s));
    pthread_mutex_unlock(&slot_lock);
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
static struct nw_slot *slot_take(void)
{
    struct nw_slot *s = NULL;
    pthread_mutex_lock(&slot_lock);
    for (unsigned i = 0; i < CP_NETWARE_SLOTS && !s; i++) if (!slots[i].used) { s = &slots[i]; memset(s, 0, sizeof(*s)); s->used = 1; }
    pthread_mutex_unlock(&slot_lock);
    return s;
}
/* Service for NDS is in use: all three hooks and a preferred tree. */
static int nds_configured(const struct cp_netware_env *env, struct pp_nds_config *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    return env->random && env->nds_config && !env->nds_config(env->ctx, cfg) && *cfg->tree;
}
/* IPX endpoint, SAP lookup of the server by name, NCP connection, negotiation. `no_server` is set when no NetWare server of that name is reachable
 * (no IPX stack, no SAP answer): the provider chain then lets the other provider try. */
static int nw_connect(struct nw_slot *s, const struct cp_netware_env *env, const char *server, int *no_server)
{
    s->env = env;
    int e = env->ipx_open(env->ctx, &s->inner, &s->endpoint);
    if (e) { if (no_server) *no_server = 1; return e; }
    if (!s->inner.send || !s->inner.recv) return -EINVAL;
    s->ops = (struct pp_ipx_ops){ s, tr_poll, tr_send, tr_recv };
    struct pp_sap_server found;
    e = pp_sap_find(&s->ops, PP_SAP_FILE_SERVER, server, env->sap_attempts ? env->sap_attempts : CP_NETWARE_SAP_ATTEMPTS,
                    env->sap_timeout_ms ? env->sap_timeout_ms : CP_NETWARE_SAP_TIMEOUT_MS, &found);
    if (e == -ENOENT) {
        /* Service for NDS: a name that is the preferred tree is found by the SAP type 0x0278 of the tree's directory servers (the nearest one answers) */
        struct pp_nds_config cfg;
        if (nds_configured(env, &cfg) && !strcasecmp(cfg.tree, server))
            e = pp_sap_find_tree(&s->ops, cfg.tree, env->sap_attempts ? env->sap_attempts : CP_NETWARE_SAP_ATTEMPTS,
                                 env->sap_timeout_ms ? env->sap_timeout_ms : CP_NETWARE_SAP_TIMEOUT_MS, &found);
    }
    if (e == -ENOENT && no_server) *no_server = 1;
    if (!e) e = pp_ncpc_open(&s->c, &s->ops, &found.address, env->ncp_retries ? env->ncp_retries : CP_NETWARE_NCP_RETRIES,
                                  env->ncp_timeout_ms ? env->ncp_timeout_ms : CP_NETWARE_NCP_TIMEOUT_MS);
    if (!e) { int signing = 0; e = pp_ncpc_negotiate(&s->c, &signing); }
    return e;
}
/* Round c25: the NDS logon of the user the open is for, when Service for NDS is in use and the server is a directory server of the preferred tree. *used is 1 when this decided the login
 * (the connection is authenticated to the tree, or the credential was refused or could not be tried: *needed / the error say which) and 0 when the bindery path is to run: Service for NDS
 * is not set up, the server is bindery-only or of another tree, the user has no NDS credential (the bindery path asks for one), or the tree does not know the user (a bindery user). */
static int nw_login_nds(struct nw_slot *s, const struct cp_netware_env *env, int *needed, int *used)
{
    struct pp_nds_config cfg; char tree[PP_NDS_TREE_MAX + 1], dir[256];
    *used = 0;
    if (!nds_configured(env, &cfg)) return 0;
    if (pp_nds_ping(&s->c, tree) || strcasecmp(tree, cfg.tree)) return 0;
    struct cp_ndscred *cred = calloc(1, sizeof(*cred)); uint8_t *ent = malloc(PP_NDS_LOGON_ENTROPY); struct pp_nds_logon_result *res = calloc(1, sizeof(*res));
    int e = cred && ent && res ? 0 : -ENOMEM, take = 0;
    if (!e) {
        int have = env->nds_credentials ? env->nds_credentials(env->ctx, cfg.tree, cred->user, sizeof(cred->user), cred->password, sizeof(cred->password)) : -ENOENT;
        if (have == -ENOENT) have = env->cache_path && !env->cache_path(env->ctx, dir, sizeof(dir)) ? cp_nwcred_find_nds(dir, cfg.tree, cred) : -ENOENT;
        if (have == -ENOENT || have == -EIO) take = 0;                               /* nothing (usable) kept for this tree: the bindery path decides whether to ask */
        else if (have) { e = have; *used = 1; }
        else take = 1;
    }
    if (!e && take) {
        int32_t code = 0;
        e = env->random(env->ctx, ent, PP_NDS_LOGON_ENTROPY);
        if (!e) e = pp_nds_logon(&s->c, &cfg, cred->user, cred->password, ent, PP_NDS_LOGON_ENTROPY, res, &code);
        if (!e) { s->nds = 1; s->nds_cfg = cfg; s->logged_in = 1; *used = 1; }
        else if (e == -ENOENT) e = 0;                                                  /* the tree has no such user: try the bindery */
        else { *used = 1; if (e == -EACCES) *needed = 1; }
    }
    if (cred) { memset(cred, 0, sizeof(*cred)); free(cred); }
    if (ent) { memset(ent, 0, PP_NDS_LOGON_ENTROPY); free(ent); }
    if (res) { memset(res, 0, sizeof(*res)); free(res); }
    return e;
}
/* The login of the user the open is for. The order is the one of the header comment; the result is 0 or an errno with `needed` set when only the user can
 * supply the credential. */
static int nw_login(struct nw_slot *s, const struct cp_netware_env *env, const char *server, int *needed)
{
    char user[PP_NCP_LOGIN_NAME + 1], password[PP_NW_PASSWORD + 1], dir[256];
    memset(user, 0, sizeof(user)); memset(password, 0, sizeof(password));
    int nds_used = 0, nds_e = nw_login_nds(s, env, needed, &nds_used);
    if (nds_used) return nds_e;                                  /* round c25: decided by the directory */
    int have = env->credentials ? env->credentials(env->ctx, server, user, sizeof(user), password, sizeof(password)) : -ENOENT;
    int e = 0, expired = 0;
    if (have == 0) {
        e = pp_ncpc_login(&s->c, PP_NCP_USER, user, password, &expired);
    } else if (have != -ENOENT) {
        e = have;
    } else {
        struct cp_nwcred rec; memset(&rec, 0, sizeof(rec));
        int c = env->cache_path && !env->cache_path(env->ctx, dir, sizeof(dir)) ? cp_nwcred_find(dir, server, &rec) : -ENOENT;
        if (c) { *needed = 1; e = -EACCES; }                    /* nothing cached for this server (or a damaged list: the user types it again) */
        else if (rec.flags & CP_NWCRED_GUEST) e = pp_ncpc_login(&s->c, PP_NCP_USER, CP_NETWARE_GUEST, "", &expired);
        else {
            e = pp_ncpc_login_stored(&s->c, PP_NCP_USER, rec.user, rec.object_id, rec.stored, &expired);
            if (e == -EACCES || e == -ESTALE || e == -ENOENT) { *needed = 1; e = -EACCES; }   /* refused or no longer this user: ask again */
        }
        memset(&rec, 0, sizeof(rec));
    }
    memset(password, 0, sizeof(password));
    if (!e) s->logged_in = 1;
    return e;
}
static int nw_open_ex(void *ctx, const char *target, int *no_server)
{
    const struct cp_netware_env *env = ctx;
    char server[PP_NCP_LOGIN_NAME + 1], queue[PP_NCP_LOGIN_NAME + 1];
    if (no_server) *no_server = 0;
    if (!env || !env->ipx_open || parse_target(target, server, queue)) { errno = EINVAL; return -1; }
    struct nw_slot *s = slot_take();
    if (!s) { errno = EBUSY; return -1; }
    int needed = 0;
    int e = nw_connect(s, env, server, no_server);
    if (!e) e = nw_login(s, env, server, &needed);
    uint8_t body[PP_NCPC_BODY], reply[PP_NCP_JOB_REPLY + 64];
    int queue_known = 0;
    if (!e && s->nds) {                                    /* round c25: an NDS connection names the queue as an NDS object in the name context first */
        char complete[PP_NDS_NAME_MAX]; struct pp_nds_entry entry; int32_t code = 0;
        if (!pp_nds_name_complete(s->nds_cfg.context, queue, complete) && !pp_nds_resolve(&s->c, complete, &entry, &code) && entry.kind == PP_NDS_REPLY_LOCAL_ENTRY) {
            s->queue_id = entry.id; queue_known = 1;
        }
    }
    if (!e && !queue_known) {                              /* the queue, by name (bindery) */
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
        int err = e == -EACCES && needed ? EACCES : nw_errno(e, s->c.completion);
        release(s, env, 1);
        if (needed && env->need_password) env->need_password(env->ctx, server, target);
        errno = err; return -1;
    }
    return CP_NETWARE_BASE + (int)(s - slots);
}
static int nw_open(void *ctx, const char *target) { return nw_open_ex(ctx, target, NULL); }
int cp_netware_verify(const struct cp_netware_env *env, const char *server, const char *user, const char *password, struct cp_nwcred *out)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!env || !env->ipx_open || !out || !server || !user || !password) return -EINVAL;
    size_t sl = strnlen(server, PP_NCP_LOGIN_NAME + 1), ul = strnlen(user, PP_NCP_LOGIN_NAME + 1);
    if (!sl || sl > PP_NCP_LOGIN_NAME || !ul || ul > PP_NCP_LOGIN_NAME) return -EINVAL;
    struct nw_slot *s = slot_take();
    if (!s) return -EBUSY;
    int no_server = 0;
    int e = nw_connect(s, env, server, &no_server);
    struct pp_nw_login_result r; int expired = 0;
    memset(&r, 0, sizeof(r));
    if (!e) {
        int guest = !strcasecmp(user, CP_NETWARE_GUEST) && !*password;
        e = pp_ncpc_login_password(&s->c, PP_NCP_USER, user, password, &r, &expired);
        if (!e) {
            s->logged_in = 1;
            snprintf(out->server, sizeof(out->server), "%s", server);
            snprintf(out->user, sizeof(out->user), "%s", user);
            out->object_id = r.object_id;
            if (guest) out->flags = CP_NWCRED_GUEST; else memcpy(out->stored, r.stored, sizeof(out->stored));
        }
    }
    memset(&r, 0, sizeof(r));
    release(s, env, 1);
    if (e == -ENOENT && !no_server) return -EACCES;        /* an unknown user name is a refused credential */
    if (e) memset(out, 0, sizeof(*out));
    return e == -EIO ? -EACCES : e;
}
int cp_netware_verify_nds(const struct cp_netware_env *env, const char *server, const char *user, const char *password, struct cp_ndscred *out)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!env || !env->ipx_open || !out || !server || !user || !password) return -EINVAL;
    struct pp_nds_config cfg;
    if (!nds_configured(env, &cfg)) return -ENOTSUP;                         /* nothing is sent: Service for NDS is not set up */
    size_t sl = strnlen(server, PP_NCP_LOGIN_NAME + 1), ul = strnlen(user, sizeof(out->user));
    if (!sl || sl > PP_NCP_LOGIN_NAME || !ul || ul >= sizeof(out->user) || strnlen(password, sizeof(out->password)) >= sizeof(out->password)) return -EINVAL;
    struct nw_slot *s = slot_take();
    if (!s) return -EBUSY;
    int no_server = 0;
    int e = nw_connect(s, env, server, &no_server);
    char tree[PP_NDS_TREE_MAX + 1];
    uint8_t *ent = NULL; struct pp_nds_logon_result *res = NULL;
    if (!e && (pp_nds_ping(&s->c, tree) || strcasecmp(tree, cfg.tree))) e = -ENOTSUP;     /* a bindery-only server, or another tree */
    if (!e) { ent = malloc(PP_NDS_LOGON_ENTROPY); res = calloc(1, sizeof(*res)); if (!ent || !res) e = -ENOMEM; }
    if (!e) e = env->random(env->ctx, ent, PP_NDS_LOGON_ENTROPY);
    int32_t code = 0;
    if (!e) e = pp_nds_logon(&s->c, &cfg, user, password, ent, PP_NDS_LOGON_ENTROPY, res, &code);
    if (!e) {
        s->logged_in = 1;
        snprintf(out->tree, sizeof(out->tree), "%s", cfg.tree);
        for (char *c = out->tree; *c; c++) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
        snprintf(out->user, sizeof(out->user), "%s", user);
        snprintf(out->password, sizeof(out->password), "%s", password);
    }
    if (ent) { memset(ent, 0, PP_NDS_LOGON_ENTROPY); free(ent); }
    if (res) { memset(res, 0, sizeof(*res)); free(res); }
    release(s, env, 1);
    if (e == -ENOENT && !no_server) e = -EACCES;                             /* an unknown user is a refused credential */
    if (e) memset(out, 0, sizeof(*out));
    return e == -EIO ? -EACCES : e;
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
static enum cp_provider chain_order = CP_PROVIDER_SMB;
static int not_an_smb_server(int e)
{
    switch (e) {
    case ENOENT: case ENODEV: case ENXIO: case EHOSTUNREACH: case ENETUNREACH: case EADDRNOTAVAIL: return 1;
    default: return 0;
    }
}
/* Windows' Multiple Provider Router: each provider in order, the first that resolves the call wins (Q155857). "Resolves" is "knows the server": a provider that
 * knows it and fails (refused, slow, queue missing) ends the open with its own reason; only "no such server" lets the next provider try. */
static int chain_open(void *ctx, const char *target)
{
    (void)ctx;
    int first_errno = ENETDOWN, tried = 0;
    for (unsigned step = 0; step < 2; step++) {
        int netware = (step == 0) == (chain_order == CP_PROVIDER_NETWARE);
        if (netware) {
            int no_server = 0;
            int h = nw_open_ex((void *)chain_env, target, &no_server);
            if (h >= 0) return h;
            int e = errno ? errno : EIO;
            if (!no_server) { errno = e; return -1; }
            if (!tried) first_errno = e;
            tried = 1;
            /* neither provider has it: the reason of the first one that knew a server, else the last */
            errno = chain_first ? first_errno : e;
        } else if (chain_first) {
            int h = chain_first->open(chain_first->ctx, target);
            if (h >= 0) return h;
            int e = errno ? errno : EIO;
            if (!not_an_smb_server(e)) { errno = e; return -1; }
            if (!tried) first_errno = e;
            tried = 1;
            errno = e;
        }
    }
    if (tried && chain_order == CP_PROVIDER_SMB && chain_first && errno == ENOENT) errno = first_errno;
    if (tried && chain_order == CP_PROVIDER_NETWARE) errno = first_errno;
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
const struct cp_net_backend *cp_netware_chain_ordered(const struct cp_net_backend *first, const struct cp_netware_env *env, enum cp_provider order)
{
    chain_first = first; chain_env = env; chain_order = order == CP_PROVIDER_NETWARE ? CP_PROVIDER_NETWARE : CP_PROVIDER_SMB;
    chain_backend = (struct cp_net_backend){ NULL, chain_open, chain_write, chain_close, chain_abort };
    return &chain_backend;
}
const struct cp_net_backend *cp_netware_chain(const struct cp_net_backend *first, const struct cp_netware_env *env)
{ return cp_netware_chain_ordered(first, env, CP_PROVIDER_SMB); }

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
static volatile int native_stopping;
void cp_netware_native_stop(void) { __atomic_store_n(&native_stopping, 1, __ATOMIC_SEQ_CST); }     /* async-signal-safe: the worker's SIGTERM handler */
static int native_poll(void *ctx) { (void)ctx; return __atomic_load_n(&native_stopping, __ATOMIC_SEQ_CST) ? -ECANCELED : 0; }
static int native_cache_path(void *ctx, char *out, size_t cap)
{ (void)ctx; return cp_nwcred_dir(out, cap) ? 0 : -ENOENT; }
/* Round c25: Service for NDS on the production environment: the settings from HKLM through the registry broker (netprint_nds.h), entropy from the kernel pool. */
static int native_random(void *ctx, void *buf, size_t n)
{
    (void)ctx;
    uint8_t *p = buf;
    while (n) {
        size_t k = n > 256 ? 256 : n;
#if defined(__i386__)
        if (getentropy(p, k)) return errno ? -errno : -EIO;
#else
        FILE *f = fopen("/dev/urandom", "rb");
        if (!f) return -errno;
        size_t got = fread(p, 1, k, f); fclose(f);
        if (got != k) return -EIO;
#endif
        p += k; n -= k;
    }
    return 0;
}
static int native_nds_config(void *ctx, struct pp_nds_config *out) { (void)ctx; return cp_nds_config_read(cp_provider_order_native(), out); }
static struct cp_netware_env native_env = { .ipx_open = native_open, .ipx_close = native_close, .poll = native_poll, .cache_path = native_cache_path,
                                            .random = native_random, .nds_config = native_nds_config };
const struct cp_netware_env *cp_netware_native_env(void) { return &native_env; }
void cp_netware_native_need_password(void (*need)(void *ctx, const char *server, const char *target), void *ctx)
{ native_env.need_password = need; native_env.ctx = ctx; }
