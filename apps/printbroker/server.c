/* See server.h. SPDX-License-Identifier: MIT */
#include "server.h"
#include "../accounts/kernel_sys.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CSC1 0x31435343u
static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t rd64(const uint8_t *p) { return rd32(p) | (uint64_t)rd32(p + 4) << 32; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void wr64(uint8_t *p, uint64_t v) { wr32(p, (uint32_t)v); wr32(p + 4, (uint32_t)(v >> 32)); }
static int call(unsigned op, struct ciuki_security_args *a, const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes)
{ a->version = 1; a->size = 64; a->operation = op; return acct_sys_security(a, in, in_bytes, out, out_bytes); }

enum pp_broker_role ppb_role_of(const struct ciuki_credential *c)
{
    if (!c->session_id || !(c->flags & CIUKI_CRED_INTERACTIVE) || c->uid == CIUKI_UID_SYSTEM || c->uid == CIUKI_UID_GUEST ||
        c->uid == CIUKI_UID_INVALID || c->primary_gid == CIUKI_GID_GUESTS || c->group_count > CIUKI_SECURITY_GROUP_MAX)
        return PP_ROLE_GUEST;
    int admin = 0, user = 0;
    for (unsigned i = 0; i < c->group_count; i++) {
        if (c->groups[i] == CIUKI_GID_GUESTS) return PP_ROLE_GUEST;
        if (c->groups[i] == CIUKI_GID_ADMINISTRATORS) admin = 1;
        if (c->groups[i] == CIUKI_GID_USERS) user = 1;
    }
    return admin ? PP_ROLE_ADMIN : user ? PP_ROLE_STANDARD : PP_ROLE_GUEST;
}
/* ---- the environment of pps_handle ---- */
static int query_peer(struct ppb_client *c, struct ciuki_credential *out)
{
    struct ciuki_security_args a = {.endpoint_fd = c->fd};
    int e = call(CIUKI_SECURITY_QUERY_PEER, &a, NULL, 0, out, 64);
    if (e) return e;
    if (a.result != c->generation || memcmp(out, &c->credential, 64)) return -ESRCH;
    return 0;
}
static int e_peer(void *ctx, void *lease, struct pps_peer *out)
{
    (void)ctx; struct ppb_client *c = lease; struct ciuki_credential cred;
    int e = query_peer(c, &cred);
    if (e) return e;
    out->uid = cred.uid; out->session = cred.session_id; out->role = ppb_role_of(&cred);
    return 0;
}
static int e_poll(void *ctx, void *lease)
{
    (void)ctx; struct ppb_client *c = lease; struct ciuki_credential cred;
    int e = query_peer(c, &cred);
    if (e) return e;
    struct ciuki_security_args a = {.session_id = cred.session_id};
    e = call(CIUKI_SECURITY_SESSION_QUERY, &a, NULL, 0, NULL, 0);
    if (e) return e == -ESRCH ? -ECANCELED : e;
    return a.state == CIUKI_SECURITY_SESSION_ACTIVE ? 0 : -ECANCELED;
}
static int e_consent(void *ctx, void *lease, uint64_t ticket, const char *target, const uint8_t digest[32], int consume,
                     char profile[64])
{
    (void)ctx; struct ppb_client *c = lease;
    struct ciuki_security_print_consent in, out;
    memset(&in, 0, sizeof(in)); memset(&out, 0, sizeof(out));
    in.version = CIUKI_SECURITY_PRINT_CONSENT_VERSION; in.size = sizeof(in); in.action = CIUKI_PRINT_CONSENT_CHECK;
    in.flags = consume ? CIUKI_PRINT_CONSENT_CONSUME : 0; in.ticket_lo = (uint32_t)ticket; in.ticket_hi = (uint32_t)(ticket >> 32);
    in.endpoint_fd = c->fd; memcpy(in.manifest, digest, 32);
    size_t n = strnlen(target, sizeof(in.target));
    if (n >= sizeof(in.target)) return -ENAMETOOLONG;
    memcpy(in.target, target, n);
    struct ciuki_security_args a = {0};
    int e = call(CIUKI_SECURITY_PRINT_CONSENT, &a, &in, sizeof(in), &out, sizeof(out));
    if (e) return e;
    if (out.profile_bytes == 0 || out.profile_bytes > sizeof(out.profile) || out.profile[out.profile_bytes - 1]) return -EIO;
    memcpy(profile, out.profile, 64);
    return 0;
}
static uint64_t e_now(void *ctx) { (void)ctx; return acct_sys_monotonic_ms(); }
static int64_t e_utc(void *ctx) { (void)ctx; return (int64_t)time(NULL); }
static int e_random(void *ctx, uint8_t nonce[16]) { (void)ctx; return acct_sys_entropy(nonce, 16); }
static int e_policy(void *ctx, unsigned *policy) { struct ppb_server *s = ctx; return ppb_reg_policy(s->registry, policy); }
static int e_put(void *ctx, const struct pp_reg_key *k) { struct ppb_server *s = ctx; return ppb_reg_put(s->registry, k); }
static int e_remove(void *ctx, const char *path) { struct ppb_server *s = ctx; return ppb_reg_remove(s->registry, path); }
int ppb_server_init(struct ppb_server *s, const char *store_root, const char *state_root, struct reg_remote *registry)
{
    if (!s || !registry) return -EINVAL;
    memset(s, 0, sizeof(*s));
    s->registry = registry;
    const struct pps_env env = {s, e_now, e_utc, e_random, e_poll, e_peer, e_consent, e_policy, e_put, e_remove};
    return pps_init(&s->pps, store_root, state_root, &env);
}
/* ---- links and frames ---- */
static int listen_fd(struct ppb_server *s)
{
    if (s->listener) return s->listener - 1;
    struct ciuki_security_link in = {.version = 1, .size = 64, .service = CIUKI_SECURITY_SERVICE_PRINT}, out = {0};
    struct ciuki_security_args a = {0};
    int e = call(CIUKI_SECURITY_SERVICE_LISTEN, &a, &in, 64, &out, 64);
    if (e) return e;
    if (out.service != CIUKI_SECURITY_SERVICE_PRINT || out.server_role != CIUKI_SECURITY_ROLE_PRINT || out.endpoint_fd < 0) {
        acct_sys_close(out.endpoint_fd); return -EPERM;
    }
    s->listener = out.endpoint_fd + 1;
    return out.endpoint_fd;
}
static void clear_body(struct ppb_client *c)
{
    if (c->body) { memset(c->body, 0, c->total); free(c->body); }
    c->body = NULL; c->received = c->total = c->op = 0; c->request = c->deadline = 0;
}
static void drop(struct ppb_server *s, struct ppb_client *c)
{
    clear_body(c);
    pps_link_gone(&s->pps, &c->link);
    if (c->used) acct_sys_close(c->fd);
    memset(c, 0, sizeof(*c)); c->fd = -1;
}
static int accept_one(struct ppb_server *s, struct ppb_client *c)
{
    struct ciuki_security_link in = {.version = 1, .size = 64, .service = CIUKI_SECURITY_SERVICE_PRINT}, out = {0};
    struct ciuki_security_args a = {0};
    int e = call(CIUKI_SECURITY_SERVICE_ACCEPT, &a, &in, 64, &out, 64);
    if (e) return e;
    struct ciuki_credential cred; memset(&a, 0, sizeof(a)); a.endpoint_fd = out.endpoint_fd;
    e = call(CIUKI_SECURITY_QUERY_PEER, &a, NULL, 0, &cred, 64);
    if (e || a.result != out.endpoint_generation || out.server_role != CIUKI_SECURITY_ROLE_PRINT) {
        acct_sys_close(out.endpoint_fd); return e ? e : -EACCES;
    }
    (void)s;
    memset(c, 0, sizeof(*c));
    c->used = 1; c->fd = out.endpoint_fd; c->generation = out.endpoint_generation; c->pid = out.peer_pid; c->credential = cred;
    c->link.lease = c;
    return 0;
}
static int send_reply(struct ppb_client *c, uint32_t op, uint64_t id, int status, const uint8_t *body, size_t n)
{
    if (status) n = 0;
    size_t at = 0;
    do {
        struct ciuki_message m; memset(&m, 0, sizeof(m)); uint8_t *p = m.data;
        size_t take = n - at; if (take > CIUKI_SECURITY_SERVICE_FRAGMENT_MAX) take = CIUKI_SECURITY_SERVICE_FRAGMENT_MAX;
        wr32(p, CSC1); wr32(p + 4, 1); wr32(p + 8, 64); wr32(p + 12, CIUKI_SECURITY_SERVICE_PRINT); wr32(p + 16, op); wr32(p + 20, 2);
        wr64(p + 24, id); wr32(p + 32, c->generation); wr32(p + 36, (uint32_t)take); wr32(p + 48, (uint32_t)status);
        wr32(p + 52, (uint32_t)n); wr32(p + 56, (uint32_t)at);
        if (take) memcpy(p + 64, body + at, take);
        m.length = (uint32_t)(64 + take);
        int e = acct_sys_channel_send(c->fd, &m);
        if (e) return e;
        at += take;
    } while (at < n);
    return 0;
}
static int frame(struct ppb_server *s, struct ppb_client *c, const struct ciuki_message *m)
{
    if (m->length < 64 || m->fd_count) return -EINVAL;
    const uint8_t *p = m->data;
    uint32_t bytes = rd32(p + 36), total = rd32(p + 52), offset = rd32(p + 56), op = rd32(p + 16);
    uint64_t id = rd64(p + 24);
    if (rd32(p) != CSC1 || rd32(p + 4) != 1 || rd32(p + 8) != 64 || rd32(p + 12) != CIUKI_SECURITY_SERVICE_PRINT ||
        rd32(p + 20) != 1 || !id || id <= c->last || rd32(p + 32) != c->generation || bytes > CIUKI_SECURITY_SERVICE_FRAGMENT_MAX ||
        m->length != 64 + bytes || rd32(p + 48) || rd32(p + 60) || total > CIUKI_SECURITY_SERVICE_BODY_MAX || offset > total ||
        bytes > total - offset || (!bytes && total)) return -EINVAL;
    if (!c->body) {
        if (offset) return -EINVAL;
        c->body = malloc(total ? total : 1); if (!c->body) return -ENOMEM;
        c->op = op; c->request = id; c->total = total; c->deadline = acct_sys_monotonic_ms() + PPB_STREAM_MS;
    }
    if (op != c->op || id != c->request || total != c->total || offset != c->received) return -EINVAL;
    if (bytes) memcpy(c->body + offset, p + 64, bytes);
    c->received += bytes;
    if (c->received < c->total) return 0;
    uint8_t *reply = s->reply; size_t used = 0;
    int e = pps_handle(&s->pps, &c->link, c->op, c->body, c->total, reply, sizeof(s->reply), &used);
    int sent = send_reply(c, c->op, c->request, e, reply, used);
    memset(reply, 0, sizeof(s->reply));
    c->last = c->request;
    clear_body(c);
    return sent;
}
int ppb_server_recover(struct ppb_server *s)
{
    unsigned settled = 0;
    int e = pps_journal_compact(&s->pps);
    int r = e ? e : pps_reconcile(&s->pps, 0, &settled);
    s->startup_open = r != 0;                    /* a registry that was not ready yet: the periodic pass retries without the bound */
    s->next_reconcile = acct_sys_monotonic_ms() + PPB_RECONCILE_MS;
    return r;
}
static void reconcile_tick(struct ppb_server *s)
{
    uint64_t now = acct_sys_monotonic_ms();
    if (!s->next_reconcile || now < s->next_reconcile) return;
    s->next_reconcile = now + PPB_RECONCILE_MS;
    int e = pps_reconcile(&s->pps, s->startup_open ? 0 : PPS_RECONCILE_AGE_S, NULL);
    if (!e) s->startup_open = 0;
}
void ppb_server_step(struct ppb_server *s, unsigned idle_ms)
{
    reconcile_tick(s);
    for (unsigned i = 0; i < PPB_LINKS; i++) {
        struct ppb_client *c = &s->clients[i];
        if (!c->used) continue;
        struct ciuki_credential cred;
        int live = query_peer(c, &cred);
        int expired = c->deadline && acct_sys_monotonic_ms() >= c->deadline;
        if (live || expired) drop(s, c);
    }
    for (unsigned i = 0; i < PPB_LINKS; i++) {
        if (s->clients[i].used) continue;
        if (accept_one(s, &s->clients[i])) { s->clients[i].fd = -1; break; }
    }
    int fds[PPB_LINKS + 1]; unsigned count = 0;
    for (unsigned i = 0; i < PPB_LINKS; i++) {
        struct ppb_client *c = &s->clients[i];
        if (!c->used) continue;
        for (unsigned burst = 0; burst < 64 && c->used; burst++) {
            struct ciuki_message m; memset(&m, 0, sizeof(m));
            int r = acct_sys_channel_recv(c->fd, &m, 0);
            if (r == -EAGAIN) break;
            if (r <= 0) { drop(s, c); break; }
            if (m.fd_count) { for (unsigned j = 0; j < m.fd_count; j++) acct_sys_close(m.fds[j]); drop(s, c); break; }
            if (frame(s, c, &m)) { drop(s, c); break; }
            if (!c->body) break;
        }
        if (c->used) fds[count++] = c->fd;
    }
    int any_free = 0;
    for (unsigned i = 0; i < PPB_LINKS; i++) if (!s->clients[i].used) any_free = 1;
    if (any_free) {
        int l = listen_fd(s);
        if (l >= 0) fds[count++] = l; else if (idle_ms > 20) idle_ms = 20;
    }
    for (unsigned i = 0; i < PPB_LINKS; i++)
        if (s->clients[i].used && s->clients[i].deadline) {
            uint64_t now = acct_sys_monotonic_ms();
            unsigned left = s->clients[i].deadline > now ? (unsigned)(s->clients[i].deadline - now) : 0;
            if (left < idle_ms) idle_ms = left;
        }
    acct_sys_wait_readable(fds, count, idle_ms);
}
void ppb_server_shutdown(struct ppb_server *s)
{
    for (unsigned i = 0; i < PPB_LINKS; i++) if (s->clients[i].used) drop(s, &s->clients[i]);
    if (s->listener) { acct_sys_close(s->listener - 1); s->listener = 0; }
}
