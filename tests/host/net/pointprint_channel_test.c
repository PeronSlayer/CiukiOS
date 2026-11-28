/* The Point and Print installer broker end to end (continuation 17): the real client (pointprint_client.c over the real
 * CSC1 client of apps/logon), the real service loop and request handling (apps/printbroker/server.c,
 * pointprint_service.c), the real commit sequence (pointprint_broker.c), the real protected store and the real
 * registry adapter (apps/printbroker/registry_w32r.c), over an authored kernel: sessions, links with the kernel's
 * authenticated peer credential, the kernel's own consent table (src/kernel/include/ciuki/print_consent.h) and an
 * authored W32R registry peer that decodes the wire requests. P1/P2 install, P6 recovery/removal and P8 authority.
 * usage: test <ne-driver-file>   SPDX-License-Identifier: MIT */
#define CIUKI_PRINT_CONSENT_HOST 1
/* The system headers first: abi.h defines _SC_* macros that glibc's unistd.h declares as enumerators. */
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../../../apps/printbroker/server.h"
#include "../../../apps/libprint/pointprint_client.h"
#include "../../../apps/accounts/kernel_sys.h"
#include "../../../sdk/win32/include/w32/server.h"
#include <ciuki/print_consent.h>
#include <ciuki/sha256.h>

static uint64_t clock_ms = 100000;
/* ---- authored kernel ---- */
struct fsess { uint32_t id, uid, gid, groups[8], count, flags; int active; char profile[64]; };
static struct fsess sess[4];
static struct fsess *session_of(uint32_t id) { for (unsigned i = 0; i < 4; i++) if (sess[i].id == id) return &sess[i]; return NULL; }
struct q { struct ciuki_message m[64]; unsigned head, n; };
struct flink { int used, accepted, client_closed, server_closed; uint32_t gen, sid; struct q c2s, s2c; };
static struct flink links[8];
static uint32_t link_generation = 40;
static struct print_consent_table consents;
static unsigned current;              /* the session whose process is "calling" the client side */
static struct ciuki_credential credential_of(const struct fsess *s)
{
    struct ciuki_credential c; memset(&c, 0, sizeof(c));
    c.version = 1; c.size = 64; c.uid = s->uid; c.primary_gid = s->gid; c.group_count = s->count;
    memcpy(c.groups, s->groups, sizeof(c.groups)); c.session_id = s->id; c.flags = s->flags;
    return c;
}
static bool consent_live(void *ctx, const struct print_consent_subject *s)
{ (void)ctx; struct fsess *x = session_of(s->session); return x && x->active && s->session_generation == 1; }
static struct print_consent_env cenv(void) { return (struct print_consent_env){clock_ms, consent_live, NULL}; }
static int qpush(struct q *q, const struct ciuki_message *m) { if (q->n == 64) return -EAGAIN; q->m[(q->head + q->n++) % 64] = *m; return 0; }
static int qpop(struct q *q, struct ciuki_message *m) { if (!q->n) return -EAGAIN; *m = q->m[q->head]; q->head = (q->head + 1) % 64; q->n--; return 1; }
/* server side (the accounts kernel_sys seam) */
static struct flink *by_server_fd(int fd) { return fd >= 200 && fd < 208 && links[fd - 200].used ? &links[fd - 200] : NULL; }
int acct_sys_security(struct ciuki_security_args *a, const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes)
{
    (void)in_bytes;
    switch (a->operation) {
    case CIUKI_SECURITY_QUERY_SELF: { struct ciuki_credential c; memset(&c, 0, sizeof(c)); c.version = 1; c.size = 64; assert(out_bytes == 64); memcpy(out, &c, 64); return 0; }
    case CIUKI_SECURITY_QUERY_PEER: {
        struct flink *l = by_server_fd(a->endpoint_fd); if (!l || l->client_closed) return -ESRCH;
        struct ciuki_credential c = credential_of(session_of(l->sid)); memcpy(out, &c, 64); a->result = l->gen; return 0;
    }
    case CIUKI_SECURITY_SESSION_QUERY: { struct fsess *s = session_of(a->session_id); if (!s) return -ESRCH; a->state = s->active ? CIUKI_SECURITY_SESSION_ACTIVE : CIUKI_SECURITY_SESSION_DEAD; return 0; }
    case CIUKI_SECURITY_SERVICE_LISTEN: {
        struct ciuki_security_link l; memset(&l, 0, sizeof(l)); l.version = 1; l.size = 64; l.service = 8; l.endpoint_fd = 300; l.server_role = 10; memcpy(out, &l, 64); return 0;
    }
    case CIUKI_SECURITY_SERVICE_ACCEPT: {
        for (unsigned i = 0; i < 8; i++) if (links[i].used && !links[i].accepted) {
            links[i].accepted = 1;
            struct ciuki_security_link l; memset(&l, 0, sizeof(l)); l.version = 1; l.size = 64; l.service = 8; l.endpoint_fd = 200 + (int)i;
            l.endpoint_generation = links[i].gen; l.server_role = 10; l.peer_pid = 77; memcpy(out, &l, 64); return 0;
        }
        return -EAGAIN;
    }
    case CIUKI_SECURITY_PRINT_CONSENT: {   /* CHECK, the PRINT role's */
        struct ciuki_security_print_consent r; memcpy(&r, in, sizeof(r)); assert(out_bytes == sizeof(r) && r.action == CIUKI_PRINT_CONSENT_CHECK);
        struct flink *l = by_server_fd(r.endpoint_fd); if (!l || l->client_closed) return -ESRCH;
        struct fsess *s = session_of(l->sid);
        struct print_consent_subject who = {s->uid, s->id, 1};
        struct print_consent_env env = cenv();
        int e = print_consent_check(&consents, &env, &who, (uint64_t)r.ticket_lo | (uint64_t)r.ticket_hi << 32, r.target, r.manifest,
                                    (r.flags & CIUKI_PRINT_CONSENT_CONSUME) != 0);
        if (e) return e;
        r.profile_bytes = (uint32_t)strlen(s->profile) + 1; memcpy(r.profile, s->profile, r.profile_bytes); memcpy(out, &r, sizeof(r)); return 0;
    }
    default: assert(!"unexpected server call");
    }
    return -ENOSYS;
}
int acct_sys_channel_send(int fd, const struct ciuki_message *m) { struct flink *l = by_server_fd(fd); if (!l || l->client_closed) return -EPIPE; return qpush(&l->s2c, m); }
int acct_sys_channel_recv(int fd, struct ciuki_message *m, int wait)
{
    (void)wait; struct flink *l = by_server_fd(fd); if (!l) return -EBADF;
    int r = qpop(&l->c2s, m); if (r == -EAGAIN && l->client_closed) return 0; return r;
}
int acct_sys_close(int fd) { struct flink *l = by_server_fd(fd); if (l) { l->server_closed = 1; l->used = 0; } return 0; }
int acct_sys_wait_readable(const int *fds, unsigned count, unsigned timeout_ms) { (void)fds; (void)count; (void)timeout_ms; return 0; }
uint32_t acct_sys_pid(void) { return 5; }
int acct_sys_pids(uint32_t *pids, unsigned capacity) { (void)pids; (void)capacity; return 0; }
uint64_t acct_sys_monotonic_ms(void) { return clock_ms; }
int acct_sys_entropy(void *buffer, size_t bytes) { static uint8_t c; for (size_t i = 0; i < bytes; i++) ((uint8_t *)buffer)[i] = (uint8_t)(0xa0 + ++c); return 0; }
int acct_sys_bootstrap_material(uint64_t v, void *b, size_t n) { (void)v; (void)b; (void)n; return -ENOSYS; }
int acct_sys_boot_flags(uint32_t *f) { *f = 0; return 0; }
int acct_sys_file_present(const char *p) { (void)p; return 0; }
void acct_sys_log(const char *line) { (void)line; }
/* client side (apps/logon lgn_client_sys) */
static int cl_security(void *ctx, struct ciuki_security_args *a, const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes)
{
    (void)ctx; (void)in_bytes; struct fsess *me = &sess[current];
    if (a->operation == CIUKI_SECURITY_SERVICE_CONNECT) {
        struct ciuki_security_link q; memcpy(&q, in, 64); assert(q.service == 8);
        if (!me->active) return -EACCES;
        for (unsigned i = 0; i < 8; i++) if (!links[i].used) {
            memset(&links[i], 0, sizeof(links[i])); links[i].used = 1; links[i].gen = ++link_generation; links[i].sid = me->id;
            struct ciuki_security_link l; memset(&l, 0, sizeof(l)); l.version = 1; l.size = 64; l.service = 8; l.endpoint_fd = 100 + (int)i;
            l.endpoint_generation = links[i].gen; l.server_role = 10; l.peer_role = 10; l.service_generation = 3; l.peer_pid = 5; l.session_id = me->id;
            memcpy(out, &l, 64); return 0;
        }
        return -EAGAIN;
    }
    assert(a->operation == CIUKI_SECURITY_PRINT_CONSENT && out_bytes == sizeof(struct ciuki_security_print_consent));
    struct ciuki_security_print_consent r; memcpy(&r, in, sizeof(r));
    /* the kernel's GRANT/REVOKE rules for the calling process */
    if (!me->active || !(me->flags & CIUKI_CRED_INTERACTIVE) || me->uid == CIUKI_UID_GUEST || me->gid == CIUKI_GID_GUESTS) return -EACCES;
    struct print_consent_subject who = {me->uid, me->id, 1}; struct print_consent_env env = cenv(); uint64_t ticket = (uint64_t)r.ticket_lo | (uint64_t)r.ticket_hi << 32;
    int e;
    if (r.action == CIUKI_PRINT_CONSENT_GRANT) { e = print_consent_grant(&consents, &env, &who, r.target, r.manifest, &ticket); r.ticket_lo = (uint32_t)ticket; r.ticket_hi = (uint32_t)(ticket >> 32); }
    else { assert(r.action == CIUKI_PRINT_CONSENT_REVOKE); e = print_consent_revoke(&consents, &who, ticket); }
    if (!e) memcpy(out, &r, sizeof(r));
    return e;
}
static struct flink *by_client_fd(int fd) { return fd >= 100 && fd < 108 && links[fd - 100].used ? &links[fd - 100] : NULL; }
static int cl_send(void *ctx, int fd, const struct ciuki_message *m) { (void)ctx; struct flink *l = by_client_fd(fd); return l ? qpush(&l->c2s, m) : -EBADF; }
static int cl_recv(void *ctx, int fd, struct ciuki_message *m) { (void)ctx; struct flink *l = by_client_fd(fd); if (!l) return -EBADF; int r = qpop(&l->s2c, m); if (r == -EAGAIN && l->server_closed) return 0; return r; }
static struct ppb_server server;
static int cl_wait(void *ctx, int fd, unsigned ms) { (void)ctx; (void)ms; ppb_server_step(&server, 0); struct flink *l = by_client_fd(fd); return l && l->s2c.n ? 1 : 0; }
static int cl_close(void *ctx, int fd) { (void)ctx; struct flink *l = by_client_fd(fd); if (l) l->client_closed = 1; return 0; }
static uint64_t cl_now(void *ctx) { (void)ctx; clock_ms += 1; return clock_ms; }
static const struct lgn_client_sys client_sys = {NULL, cl_security, cl_send, cl_recv, cl_wait, cl_close, cl_now};

/* ---- authored W32R registry peer ---- */
struct fkey { char path[512]; unsigned used, count; struct { char name[64]; uint32_t type, bytes; uint8_t data[1024]; } v[24]; };
static struct fkey keys[16];
static struct { uint32_t handle; int key; } handles[16];
static uint32_t next_handle = 0x40;
static unsigned reg_requests, reg_writes;   /* reg_requests: every W32R exchange (asserted below) */ static char reg_log[64][600]; static unsigned reg_log_n;
static int reg_fail_op;               /* nonzero: that W32R op fails with ERROR_ACCESS_DENIED */
static int find_key(const char *path) { for (int i = 0; i < 16; i++) if (keys[i].used && !strcasecmp(keys[i].path, path)) return i; return -1; }
static void reg_reset(void)
{
    memset(keys, 0, sizeof(keys)); memset(handles, 0, sizeof(handles)); reg_requests = reg_writes = reg_log_n = 0; reg_fail_op = 0;
    keys[0].used = 1; strcpy(keys[0].path, "Software\\Microsoft\\Driver Signing");
    keys[0].count = 1; strcpy(keys[0].v[0].name, "Policy"); keys[0].v[0].type = 3; keys[0].v[0].bytes = 4;   /* Policy 0 */
    keys[1].used = 1; strcpy(keys[1].path, "System\\CurrentControlSet\\Control\\Print\\Environments\\Windows 4.0\\Drivers");
}
static void set_policy(unsigned p) { keys[0].v[0].data[0] = (uint8_t)p; }
static int handle_key(uint32_t h) { for (unsigned i = 0; i < 16; i++) if (handles[i].handle == h) return handles[i].key; return -1; }
int reg_remote_win32(struct reg_remote *r, const void *in, size_t n, void *out, size_t cap, size_t *used)
{
    (void)r; struct w32r_request q; assert(n >= sizeof(q)); memcpy(&q, in, sizeof(q));
    assert(q.version == 1 && n == sizeof(q) + q.path_bytes + q.name_bytes + q.data_bytes && cap >= sizeof(struct w32r_reply));
    const char *path = (const char *)in + sizeof(q), *name = path + q.path_bytes; const uint8_t *data = (const uint8_t *)name + q.name_bytes;
    assert(!path[q.path_bytes - 1] && !name[q.name_bytes - 1]);
    reg_requests++;
    struct w32r_reply rep; memset(&rep, 0, sizeof(rep)); rep.version = 1; uint8_t *tail = (uint8_t *)out + sizeof(rep); *used = sizeof(rep);
    if (reg_log_n < 64) snprintf(reg_log[reg_log_n++], 600, "%u %08x %s | %s", q.op, q.key, path, name);
    if (q.op == W32R_OPEN || q.op == W32R_CREATE) {
        assert(q.key == W32R_HKLM);
        if (reg_fail_op == (int)q.op) { rep.error = 5; }
        else {
            int k = find_key(path);
            if (k < 0 && q.op == W32R_OPEN) rep.error = 2;
            else {
                if (k < 0) { for (k = 0; k < 16 && keys[k].used; k++) {}
                assert(k < 16); keys[k].used = 1; snprintf(keys[k].path, sizeof(keys[k].path), "%s", path); reg_writes++; }
                unsigned h; for (h = 0; h < 16 && handles[h].handle; h++) {}
                assert(h < 16);
                handles[h].handle = next_handle++; handles[h].key = k; rep.key = handles[h].handle;
            }
        }
    } else if (q.op == W32R_CLOSE) { for (unsigned i = 0; i < 16; i++) if (handles[i].handle == q.key) handles[i].handle = 0; }
    else if (q.op == W32R_SET) {
        int k = handle_key(q.key); assert(k >= 0 && !*path);
        if (reg_fail_op == (int)q.op) rep.error = 5;
        else {
            assert(keys[k].count < 24 && q.data_bytes <= 1024); unsigned i = keys[k].count++;
            snprintf(keys[k].v[i].name, 64, "%s", name); keys[k].v[i].type = q.type; keys[k].v[i].bytes = q.data_bytes; memcpy(keys[k].v[i].data, data, q.data_bytes); reg_writes++;
        }
    } else if (q.op == W32R_QUERY) {
        int k = handle_key(q.key); assert(k >= 0); rep.error = 2;
        for (unsigned i = 0; i < keys[k].count; i++) if (!strcasecmp(keys[k].v[i].name, name)) {
            rep.error = 0; rep.type = keys[k].v[i].type; rep.data_bytes = keys[k].v[i].bytes; memcpy(tail, keys[k].v[i].data, keys[k].v[i].bytes); *used += keys[k].v[i].bytes;
        }
    } else if (q.op == W32R_DELETE_KEY) {
        int k = handle_key(q.key); assert(k >= 0);
        char full[600]; snprintf(full, sizeof(full), "%s\\%s", keys[k].path, path);
        int t = find_key(full); if (reg_fail_op == (int)q.op) rep.error = 5; else if (t < 0) rep.error = 2; else { memset(&keys[t], 0, sizeof(keys[t])); reg_writes++; }
    } else assert(!"unexpected W32R op");
    memcpy(out, &rep, sizeof(rep)); return 0;
}

/* ---- authored packages ---- */
static uint8_t *ne_bytes; static size_t ne_size;
struct mem { struct pp_metadata md; uint8_t *bytes[PP_FILES]; uint32_t size[PP_FILES]; };
static uint64_t mem_now(void *v) { (void)v; return clock_ms; }
static int mem_poll(void *v) { (void)v; return 0; }
static int mem_open(void *v, const char *name, uint64_t end, uint32_t *h, uint32_t *size, uint64_t *g)
{ struct mem *m = v; (void)end; for (unsigned i = 0; i < m->md.count; i++) if (!strcmp(m->md.files[i].name, name)) { *h = i + 1; *size = m->size[i]; *g = 1; return 0; } return -ENOENT; }
static int mem_read(void *v, uint32_t h, uint32_t off, void *p, unsigned n, uint64_t end)
{ struct mem *m = v; (void)end; unsigned i = h - 1; if (off > m->size[i]) return -EINVAL; if (n > m->size[i] - off) n = m->size[i] - off; memcpy(p, m->bytes[i] + off, n); return (int)n; }
static int mem_inspect(void *v, uint32_t h, uint64_t end, uint32_t *size, uint64_t *g) { struct mem *m = v; (void)end; *size = m->size[h - 1]; *g = 1; return 0; }
static int mem_close(void *v, uint32_t h) { (void)v; (void)h; return 0; }
struct built { struct pp_metadata md; struct pp_manifest mf; struct pp_package *package; struct mem *mem; };
static void build(struct built *b, const char *model, uint32_t revision, const char *marker)
{
    memset(b, 0, sizeof(*b));
    struct mem *m = calloc(1, sizeof(*m)); assert(m); b->mem = m; struct pp_metadata *md = &m->md;
    md->peer = PP_NT; md->revision = revision; md->count = 2;
    snprintf(md->model, sizeof(md->model), "%s", model); strcpy(md->environment, "Windows 4.0");
    strcpy(md->source, "\\\\server\\print$\\win40\\0"); strcpy(md->datatype, "RAW");
    strcpy(md->driver, "driver.drv"); strcpy(md->config, "driver.drv"); strcpy(md->data, "model.dat");
    strcpy(md->files[0].name, "driver.drv"); strcpy(md->files[1].name, "model.dat");
    m->bytes[0] = ne_bytes; m->size[0] = (uint32_t)ne_size; m->bytes[1] = (uint8_t *)strdup(marker); m->size[1] = (uint32_t)strlen(marker);
    for (unsigned i = 0; i < md->count; i++) {
        struct sha256_ctx h; sha256_init(&h); sha256_update(&h, m->bytes[i], m->size[i]);
        b->mf.files[i].bytes = m->size[i]; sha256_final(&h, b->mf.files[i].digest); b->mf.bytes += m->size[i];
    }
    b->mf.count = md->count; b->md = *md;
    assert(!pp_metadata_digest(md, b->mf.metadata)); assert(!pp_manifest_digest(&b->mf, b->mf.digest));
    struct pp_package_ops ops = {m, mem_now, mem_poll, mem_open, mem_read, mem_inspect, mem_close};
    assert(!pp_package_open(md, NULL, &b->mf, &ops, &b->package));
}
static void destroy(struct built *b) { pp_package_close(b->package); free(b->mem->bytes[1]); free(b->mem); memset(b, 0, sizeof(*b)); }

/* ---- the test world ---- */
static char root[64], store[96], state[96], temp[96];
static struct reg_remote fake_remote = {.fd = -1};
static unsigned created, create_fail;
static int create_printer(void *ctx, const struct pp_install_request *q, unsigned *index)
{ (void)ctx; (void)q; if (create_fail) return -(int)create_fail; *index = 3 + created++; return 0; }
static void world_reset(void)
{
    reg_reset(); memset(links, 0, sizeof(links)); memset(&consents, 0, sizeof(consents)); created = create_fail = 0;
    char cmd[300]; snprintf(cmd, sizeof(cmd), "rm -rf %s/store %s/state %s/p0 %s/p1 %s/p2", root, root, root, root, root); assert(!system(cmd));
    snprintf(cmd, sizeof(cmd), "mkdir -p %s/p0/Temp %s/p1/Temp %s/p2/Temp", root, root, root); assert(!system(cmd));
    assert(!ppb_server_init(&server, store, state, &fake_remote));
    unsigned removed; assert(!pps_recover(&server.pps, &removed));
}
static void sess_init(unsigned i, uint32_t id, uint32_t uid, int admin, int guest)
{
    struct fsess *s = &sess[i]; memset(s, 0, sizeof(*s)); s->id = id; s->uid = uid; s->active = 1; s->flags = CIUKI_CRED_INTERACTIVE;
    s->gid = guest ? CIUKI_GID_GUESTS : CIUKI_GID_USERS; s->groups[0] = admin ? CIUKI_GID_ADMINISTRATORS : s->gid; s->count = 1;
    if (admin) { s->groups[1] = CIUKI_GID_USERS; s->count = 2; }
    snprintf(s->profile, sizeof(s->profile), "%s/p%u", root, i);
}
struct inst {
    struct ppc c; struct pp_install_request q; struct pp_stage stage; struct built *b;
    struct ppw_reply reply; struct pp_install_result result;
};
static void inst_prepare(struct inst *x, struct built *b, unsigned who, const char *printer, int grant)
{
    memset(x, 0, sizeof(*x)); x->b = b; current = who; ppc_init(&x->c, &client_sys);
    struct pp_install_request *q = &x->q;
    strcpy(q->target, "\\\\SERVER\\Laser"); memcpy(q->manifest_digest, b->mf.digest, 32); strcpy(q->model, b->md.model);
    snprintf(q->printer_name, sizeof(q->printer_name), "%s", printer); q->make_default = 1; q->capture = 1;
    if (grant) assert(!ppc_consent(&x->c, q->target, q->manifest_digest, &q->consent_ticket) && q->consent_ticket);
    char dir[128]; snprintf(dir, sizeof(dir), "%s/Temp", sess[who].profile);
    uint8_t nonce[16]; memset(nonce, 0, 16); static uint8_t n; nonce[0] = ++n; nonce[1] = (uint8_t)who;
    assert(!ppc_restage(b->package, dir, nonce, &x->stage));
}
static void inst_same(struct inst *x) { x->q.existing = PP_EXISTING_SAME; memcpy(x->q.existing_digest, x->b->mf.digest, 32); }
static int inst_run(struct inst *x, unsigned ack) { return ppc_install(&x->c, &x->q, &x->b->md, &x->stage, ack, create_printer, NULL, &x->result, &x->reply); }
static void inst_done(struct inst *x) { pp_stage_abort(&x->stage); ppc_close(&x->c); }
static int driver_key_values(const char *model, struct pp_reg_key *out)
{
    char path[600]; snprintf(path, sizeof(path), "%s\\%s", PP_REG_DRIVERS, model);
    int k = find_key(path); if (k < 0) return -ENOENT;
    memset(out, 0, sizeof(*out)); snprintf(out->path, sizeof(out->path), "%s", keys[k].path); out->count = keys[k].count;
    for (unsigned i = 0; i < keys[k].count; i++) {
        struct pp_reg_value *v = &out->values[i]; snprintf(v->name, sizeof(v->name), "%s", keys[k].v[i].name); v->type = keys[k].v[i].type;
        if (v->type == PP_REG_SZ || v->type == PP_REG_MULTI_SZ) { v->bytes = keys[k].v[i].bytes / 2; for (unsigned j = 0; j < v->bytes; j++) { assert(!keys[k].v[i].data[2 * j + 1]); v->data[j] = keys[k].v[i].data[2 * j]; } }
        else { v->bytes = keys[k].v[i].bytes; memcpy(v->data, keys[k].v[i].data, v->bytes); }
    }
    return 0;
}
static unsigned store_generations(const char *model)
{
    struct pp_store_ops ops = {NULL, mem_now, mem_poll}; struct pp_store_entry e[8]; unsigned n = 0;
    struct stat st; if (stat(store, &st)) return 0;
    assert(!pp_store_find(store, model, &ops, e, 8, &n)); return n;
}
static void expect_driver(struct built *b)
{
    struct pp_reg_key got, want; assert(!driver_key_values(b->md.model, &got) && !pp_reg_driver(&b->md, b->md.model, &want));
    uint8_t g[32], w[32]; assert(!pp_reg_digest(&got, g) && !pp_reg_digest(&want, w) && !memcmp(g, w, 32));
}
static unsigned count_dir(const char *path) { DIR *d = opendir(path); unsigned n = 0; if (!d) return 0; struct dirent *e; while ((e = readdir(d))) if (e->d_name[0] != '.') n++; closedir(d); return n; }
static unsigned stage_leftovers(unsigned who) { char p[128]; snprintf(p, sizeof(p), "%s/Temp", sess[who].profile); return count_dir(p); }

static int64_t fake_utc;
static int64_t t_utc(void *ctx) { (void)ctx; return fake_utc; }
static void journal_line(unsigned phase, const uint8_t digest[32], unsigned uid, int64_t when)
{
    char path[200], hex[65]; snprintf(path, sizeof(path), "%s/journal", state);
    for (unsigned i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    FILE *f = fopen(path, "ab"); assert(f); fprintf(f, "%u %s %u %lld\n", phase, hex, uid, (long long)when); assert(!fclose(f));
}
static unsigned journal_lines(void)
{
    char path[200], b[16384]; snprintf(path, sizeof(path), "%s/journal", state);
    FILE *f = fopen(path, "rb"); if (!f) return 0; size_t n = fread(b, 1, sizeof(b) - 1, f); fclose(f); unsigned k = 0; for (size_t i = 0; i < n; i++) k += b[i] == '\n'; return k;
}
/* A COMMIT that the client never finishes: returns with the link still open when keep_open, else closed. */
static void abandoned_commit(struct inst *x, struct built *b, const char *printer, struct lgn_client *link, int keep_open)
{
    inst_prepare(x, b, 0, printer, 1);
    struct ppw_commit w; memset(&w, 0, sizeof(w)); w.version = 1; w.ticket = x->q.consent_ticket; strcpy(w.target, x->q.target);
    memcpy(w.manifest_digest, b->mf.digest, 32); strcpy(w.model, b->md.model); strcpy(w.printer_name, printer); strcpy(w.environment, "Windows 4.0");
    strcpy(w.driver, b->md.driver); strcpy(w.data, b->md.data); strcpy(w.config, b->md.config); strcpy(w.datatype, "RAW"); strcpy(w.source, b->md.source);
    strcpy(w.stage, x->stage.path); w.peer = PP_NT; w.revision = 1;
    struct ppw_reply r; size_t used; int st;
    lgn_client_init(link, &client_sys, PPW_SERVICE, PPW_ROLE);
    assert(!lgn_client_call(link, PPW_COMMIT, 0, &w, sizeof(w), &r, sizeof(r), &used, &st, 1000) && !st && !r.status && r.pending);
    if (!keep_open) { lgn_client_close(link); ppb_server_step(&server, 0); }
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *f = fopen(argv[1], "rb"); assert(f); fseek(f, 0, SEEK_END); ne_size = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    ne_bytes = malloc(ne_size); assert(fread(ne_bytes, 1, ne_size, f) == ne_size); fclose(f);
    snprintf(root, sizeof(root), "/tmp/ppch-XXXXXX"); assert(mkdtemp(root));
    snprintf(store, sizeof(store), "%s/store", root); snprintf(state, sizeof(state), "%s/state", root); snprintf(temp, sizeof(temp), "%s/Temp", root);
    sess_init(0, 9, 1001, 0, 0); sess_init(1, 10, 1002, 1, 0); sess_init(2, 11, CIUKI_UID_GUEST, 0, 1);
    struct built a, a2, a3; build(&a, "Authored Laser", 1, "alpha"); build(&a2, "Authored Laser", 2, "beta"); build(&a3, "Authored Laser", 0, "old");
    struct inst x; int e; struct pp_reg_key key;

    /* P1/P2: a Standard user installs through the channel; the printer is made in the user's own process. */
    world_reset(); inst_prepare(&x, &a, 0, "Laser on SERVER", 1);
    assert(stage_leftovers(0) == 1);
    e = inst_run(&x, 0); assert(!e && x.result.printer_index == 3 && created == 1);
    expect_driver(&a); assert(store_generations("Authored Laser") == 1);
    assert(pps_refs(&server.pps, a.mf.digest) == 1 && pps_journal_phase(&server.pps, a.mf.digest) == PP_PHASE_PRINTER_CREATED);
    assert(find_key("System\\CurrentControlSet\\Control\\Print\\Printers\\Laser on SERVER") < 0);   /* no machine printer key, no HKLM write but the driver */
    assert(reg_requests >= reg_log_n && reg_log_n > 3);
    for (unsigned i = 0; i < reg_log_n; i++) {    /* the broker only touches the driver key (and reads the signing policy) */
        const char *at = strchr(reg_log[i], ' '); assert(at);
        assert(strstr(reg_log[i], "Environments\\Windows 4.0\\Drivers") || strstr(reg_log[i], "Driver Signing") || atoi(reg_log[i]) == W32R_CLOSE || atoi(reg_log[i]) == W32R_SET || atoi(reg_log[i]) == W32R_QUERY || atoi(reg_log[i]) == W32R_DELETE_KEY);
    }
    /* the consent was spent: the same ticket cannot be used again */
    struct print_consent_env env = cenv(); struct print_consent_subject who0 = {1001, 9, 1};
    assert(print_consent_check(&consents, &env, &who0, x.q.consent_ticket, "\\\\SERVER\\Laser", a.mf.digest, false) == -ENOENT);
    inst_done(&x); assert(stage_leftovers(0) == 0);
    puts("P1/P2 install: consent, staged snapshot, broker re-read, store, driver key, user-side printer, references, journal PASS");

    /* continuation 21: the server-less installation (Have Disk, AddPrinterDriver): the local target, an administrator's act, driver key and no printer. */
    {
        struct inst y; unsigned journal_before;
        world_reset(); inst_prepare(&y, &a, 1, "", 0);
        strcpy(y.q.target, PP_LOCAL_TARGET); y.q.driver_only = 1; y.q.printer_name[0] = 0; y.q.make_default = y.q.capture = 0;
        assert(!ppc_consent(&y.c, y.q.target, y.q.manifest_digest, &y.q.consent_ticket) && y.q.consent_ticket);
        e = ppc_install(&y.c, &y.q, &y.b->md, &y.stage, 0, NULL, NULL, &y.result, &y.reply);
        assert(!e && !y.reply.pending && !created && store_generations("Authored Laser") == 1);
        expect_driver(&a);
        assert(pps_refs(&server.pps, a.mf.digest) == 0 && pps_journal_phase(&server.pps, a.mf.digest) == PP_PHASE_DRIVER_INSTALLED);
        for (unsigned i = 0; i < reg_log_n; i++) assert(!strstr(reg_log[i], "Printers\\"));                          /* no printer key anywhere */
        { struct print_consent_env env = cenv(); struct print_consent_subject who1 = {1002, 10, 1};
          assert(print_consent_check(&consents, &env, &who1, y.q.consent_ticket, PP_LOCAL_TARGET, a.mf.digest, false) == -ENOENT); }   /* spent */
        unsigned settled = 99; assert(!pps_reconcile(&server.pps, 0, &settled) && settled == 0);                       /* complete: recovery leaves it */
        expect_driver(&a); inst_done(&y);
        /* a Standard user cannot: the broker refuses before anything is read or written; so does a driver-only request on a server's queue */
        world_reset(); inst_prepare(&y, &a, 0, "", 0);
        strcpy(y.q.target, PP_LOCAL_TARGET); y.q.driver_only = 1; y.q.printer_name[0] = 0; y.q.make_default = y.q.capture = 0;
        assert(!ppc_consent(&y.c, y.q.target, y.q.manifest_digest, &y.q.consent_ticket));
        e = ppc_install(&y.c, &y.q, &y.b->md, &y.stage, 0, NULL, NULL, &y.result, &y.reply);
        assert(e == -EACCES && !reg_writes && !created && !store_generations("Authored Laser") && pp_win32_error(e) == 5);
        y.q.driver_only = 0; strcpy(y.q.port, "/dev/lpt0"); strcpy(y.q.printer_name, "Local"); e = ppc_install(&y.c, &y.q, &y.b->md, &y.stage, 0, create_printer, NULL, &y.result, &y.reply);
        assert(e == -EACCES && !created && !reg_writes);                                                               /* a local printer too */
        inst_done(&y);
        world_reset(); inst_prepare(&y, &a, 1, "", 1);                                                                 /* an administrator, a server's queue */
        y.q.driver_only = 1; e = ppc_install(&y.c, &y.q, &y.b->md, &y.stage, 0, NULL, NULL, &y.result, &y.reply);
        assert(e == -EINVAL && !reg_writes && !store_generations("Authored Laser")); inst_done(&y);
        /* Guest: no consent at all */
        world_reset(); inst_prepare(&y, &a, 2, "", 0);
        assert(ppc_consent(&y.c, PP_LOCAL_TARGET, y.q.manifest_digest, &y.q.consent_ticket) == -EACCES); inst_done(&y);
        /* a different driver of the same model: the administrator's answer applies, nothing uses the old one, the key follows the replacement */
        world_reset();
        inst_prepare(&y, &a, 1, "", 0); strcpy(y.q.target, PP_LOCAL_TARGET); y.q.driver_only = 1; y.q.printer_name[0] = 0; y.q.make_default = y.q.capture = 0;
        assert(!ppc_consent(&y.c, y.q.target, y.q.manifest_digest, &y.q.consent_ticket) && !ppc_install(&y.c, &y.q, &y.b->md, &y.stage, 0, NULL, NULL, &y.result, &y.reply)); inst_done(&y);
        inst_prepare(&y, &a2, 1, "", 0); strcpy(y.q.target, PP_LOCAL_TARGET); y.q.driver_only = 1; y.q.printer_name[0] = 0; y.q.make_default = y.q.capture = 0;
        y.q.existing = PP_EXISTING_DIFFERENT; memcpy(y.q.existing_digest, a.mf.digest, 32);
        assert(!ppc_consent(&y.c, y.q.target, y.q.manifest_digest, &y.q.consent_ticket));
        e = ppc_install(&y.c, &y.q, &y.b->md, &y.stage, 0, NULL, NULL, &y.result, &y.reply); assert(e == -EINVAL);   /* a different installed driver needs an answer */
        y.q.answer = PP_ANSWER_REPLACE; e = ppc_install(&y.c, &y.q, &y.b->md, &y.stage, 0, NULL, NULL, &y.result, &y.reply);
        assert(!e && y.result.replaced && store_generations("Authored Laser") == 2); expect_driver(&a2); inst_done(&y);
        journal_before = journal_lines(); (void)journal_before;
        /* a local printer on a port, by an administrator: the driver is installed by the broker, the printer made by the user's own process with that port */
        world_reset(); inst_prepare(&y, &a, 1, "Local Laser", 0); strcpy(y.q.target, PP_LOCAL_TARGET); strcpy(y.q.port, "/dev/lpt0");
        assert(!ppc_consent(&y.c, y.q.target, y.q.manifest_digest, &y.q.consent_ticket));
        e = ppc_install(&y.c, &y.q, &y.b->md, &y.stage, 0, create_printer, NULL, &y.result, &y.reply);
        assert(!e && created == 1 && y.result.printer_index == 3 && pps_refs(&server.pps, a.mf.digest) == 1 && pps_journal_phase(&server.pps, a.mf.digest) == PP_PHASE_PRINTER_CREATED);
        expect_driver(&a); inst_done(&y);
        puts("PASS continuation 21 server-less install: local target, administrators only (Standard, Guest, wrong target refused before anything is written), driver key and no printer, consent spent, recovery leaves it, replace answer, local printer made by the user's process");
    }

    /* The same package again: nothing to answer, nothing published twice, the printer is made once more. */
    inst_prepare(&x, &a, 0, "Laser 2", 1); inst_same(&x); e = inst_run(&x, 0); assert(!e && created == 2 && store_generations("Authored Laser") == 1);
    assert(pps_refs(&server.pps, a.mf.digest) == 2); inst_done(&x);

    /* P8: Guest and a missing, foreign or wrong consent never reach the stage. */
    world_reset(); inst_prepare(&x, &a, 2, "G", 0);
    assert(ppc_consent(&x.c, x.q.target, x.q.manifest_digest, &x.q.consent_ticket) == -EACCES);   /* the kernel refuses Guest */
    x.q.consent_ticket = 1; e = inst_run(&x, 0); assert(e == -EACCES && !created && !reg_writes && !store_generations("Authored Laser")); inst_done(&x);
    inst_prepare(&x, &a, 0, "NoConsent", 0); x.q.consent_ticket = 12345; e = inst_run(&x, 0); assert(e == -ENOENT && !reg_writes && !created); inst_done(&x);
    inst_prepare(&x, &a, 0, "Foreign", 1);
    { struct inst y; inst_prepare(&y, &a, 1, "Other user", 0); y.q.consent_ticket = x.q.consent_ticket; e = inst_run(&y, 0); assert(e == -EACCES && !reg_writes && !created); inst_done(&y); }
    { char t[128]; strcpy(t, x.q.target); strcpy(x.q.target, "\\\\SERVER\\Other"); e = inst_run(&x, 0); assert(e == -EACCES); strcpy(x.q.target, t); }
    { uint8_t d = x.q.manifest_digest[0]; x.q.manifest_digest[0] ^= 1; e = inst_run(&x, 0); assert(e == -EACCES); x.q.manifest_digest[0] = d; }
    assert(!reg_writes && !created && !store_generations("Authored Laser")); inst_done(&x);
    puts("P8 authority: Guest, no/foreign/wrong-queue/wrong-digest consent refused before the stage is read, nothing written PASS");

    /* P8: the staging location is the consenting user's own profile Temp; nothing else is read. */
    world_reset(); inst_prepare(&x, &a, 0, "Path", 1);
    { struct pp_stage bad = x.stage; char p[PP_PATH];
      snprintf(p, sizeof(p), "%s/p1/Temp/%s", root, strrchr(x.stage.path, '/') + 1); snprintf(bad.path, sizeof(bad.path), "%s", p);   /* another user's profile */
      e = ppc_install(&x.c, &x.q, &a.md, &bad, 0, create_printer, NULL, &x.result, &x.reply); assert(e == -EACCES);
      snprintf(bad.path, sizeof(bad.path), "%s/p0/Temp/../../p0/Temp/%s", root, strrchr(x.stage.path, '/') + 1); e = ppc_install(&x.c, &x.q, &a.md, &bad, 0, create_printer, NULL, &x.result, &x.reply); assert(e == -EACCES);
      snprintf(bad.path, sizeof(bad.path), "%s/p0/Temp/other", root); e = ppc_install(&x.c, &x.q, &a.md, &bad, 0, create_printer, NULL, &x.result, &x.reply); assert(e == -EACCES);
      snprintf(bad.path, sizeof(bad.path), "/etc/pp-00000000000000000000000000000000"); e = ppc_install(&x.c, &x.q, &a.md, &bad, 0, create_printer, NULL, &x.result, &x.reply); assert(e == -EACCES); }
    assert(!pps_stage_allowed("/Windows/Profiles/u1", "/Windows/Profiles/u1/Temp/pp-00112233445566778899aabbccddeeff"));
    assert(pps_stage_allowed("/Windows/Profiles/u1", "/Windows/Profiles/u10/Temp/pp-00112233445566778899aabbccddeeff") == -EACCES);
    assert(pps_stage_allowed("/Windows/Profiles/u1", "/Windows/Profiles/u1/Temp//pp-00112233445566778899aabbccddeeff") == -EACCES);
    assert(pps_stage_allowed("/Windows/Profiles/u1", "/Windows/Profiles/u1/Temp/pp-00112233445566778899AABBCCDDEEFF") == -EACCES);
    assert(pps_stage_allowed("/Windows/Profiles/u1", "/Windows/Profiles/u1/pp-00112233445566778899aabbccddeeff\\x") == -EACCES);
    assert(!reg_writes && !created && !store_generations("Authored Laser")); inst_done(&x);
    puts("P8 stage: another user's profile, dot-dot, non-attempt leaf, outside the profile and prefix collisions refused PASS");

    /* P5/P6: a staged byte changed after the consent: the broker's own hash refuses, nothing is published. */
    world_reset(); inst_prepare(&x, &a, 0, "Tamper", 1);
    { char p[PP_PATH + 16]; snprintf(p, sizeof(p), "%s/model.dat", x.stage.path); int fd = open(p, O_WRONLY); assert(fd >= 0); assert(write(fd, "X", 1) == 1); close(fd); }
    e = inst_run(&x, 0); assert(e < 0 && !reg_writes && !created && !store_generations("Authored Laser") && !count_dir(store) && !pps_refs(&server.pps, a.mf.digest)); inst_done(&x);
    /* a manifest of another candidate than the consented digest */
    inst_prepare(&x, &a2, 0, "Swap", 1);
    { struct built *w = &a; unsigned n = 0; (void)w; (void)n; memcpy(x.q.manifest_digest, a2.mf.digest, 32); }
    { /* consent for a2's digest, staging of a2 but the request claims a's metadata */
      struct pp_metadata lie = a2.md; strcpy(lie.driver, "model.dat"); e = ppc_install(&x.c, &x.q, &lie, &x.stage, 0, create_printer, NULL, &x.result, &x.reply); assert(e < 0 && !reg_writes && !created); }
    inst_done(&x);
    puts("P5/P6 integrity: tampered staged byte and a forged metadata proposal refused by the broker's own snapshot, nothing published PASS");

    /* P6: printer creation fails in the user's profile: the driver key this call wrote is removed again. */
    world_reset(); inst_prepare(&x, &a, 0, "Fails", 1); create_fail = ENOSPC;
    e = inst_run(&x, 0); assert(e == -ENOSPC && created == 0 && find_key("System\\CurrentControlSet\\Control\\Print\\Environments\\Windows 4.0\\Drivers\\Authored Laser") < 0);
    assert(store_generations("Authored Laser") == 1 && !pps_refs(&server.pps, a.mf.digest) && pps_journal_phase(&server.pps, a.mf.digest) == PP_PHASE_DRIVER_REGISTERED);
    inst_done(&x);
    /* ...and the consent was not spent by the failure: the retry needs no second confirmation. */
    inst_prepare(&x, &a, 0, "Fails", 0); inst_same(&x); x.q.consent_ticket = 0; create_fail = 0; assert(!ppc_consent(&x.c, x.q.target, x.q.manifest_digest, &x.q.consent_ticket));
    e = inst_run(&x, 0); assert(!e && created == 1); expect_driver(&a); inst_done(&x);
    puts("P6 failure after registration: fresh driver key removed, store generation kept, consent usable for the retry PASS");

    /* P6: the client vanishes between COMMIT and FINISH: the driver stays (a complete generation), no reference. */
    world_reset(); inst_prepare(&x, &a, 0, "Vanish", 1);
    {   /* hand-driven COMMIT then close the link */
        struct ppw_commit w; memset(&w, 0, sizeof(w)); w.version = 1; w.ticket = x.q.consent_ticket; strcpy(w.target, x.q.target);
        memcpy(w.manifest_digest, a.mf.digest, 32); strcpy(w.model, a.md.model); strcpy(w.printer_name, "Vanish"); strcpy(w.environment, "Windows 4.0");
        strcpy(w.driver, a.md.driver); strcpy(w.data, a.md.data); strcpy(w.config, a.md.config); strcpy(w.datatype, "RAW"); strcpy(w.source, a.md.source);
        strcpy(w.stage, x.stage.path); w.peer = PP_NT; w.revision = 1;
        struct ppw_reply r; size_t used; int st;
        struct lgn_client link; lgn_client_init(&link, &client_sys, PPW_SERVICE, PPW_ROLE);
        assert(!lgn_client_call(&link, PPW_COMMIT, 0, &w, sizeof(w), &r, sizeof(r), &used, &st, 1000) && !st && !r.status && r.pending);
        /* a second COMMIT on the same link before FINISH is busy */
        assert(!lgn_client_call(&link, PPW_COMMIT, 0, &w, sizeof(w), &r, sizeof(r), &used, &st, 1000) && !st && r.status == -EBUSY);
        lgn_client_close(&link); ppb_server_step(&server, 0);
    }
    expect_driver(&a); assert(!pps_refs(&server.pps, a.mf.digest) && pps_journal_phase(&server.pps, a.mf.digest) == PP_PHASE_DRIVER_REGISTERED);
    inst_done(&x);
    inst_prepare(&x, &a, 0, "After", 1); inst_same(&x); e = inst_run(&x, 0); assert(!e && pps_refs(&server.pps, a.mf.digest) == 1 && store_generations("Authored Laser") == 1); inst_done(&x);
    puts("P6 abandoned commit: driver key and generation kept, no reference, the next install of the same package succeeds PASS");


    /* P6: the journal-driven recovery pass (continuation 18). */
    {
        const char *drv = "System\\CurrentControlSet\\Control\\Print\\Environments\\Windows 4.0\\Drivers\\Authored Laser";
        unsigned settled;
        /* An abandoned registration is reconciled only after its bound, never while a commit still waits for its FINISH. */
        world_reset(); fake_utc = (int64_t)time(NULL); server.pps.env.utc = t_utc;
        struct lgn_client link;
        abandoned_commit(&x, &a, "Pending", &link, 1);
        assert(!pps_reconcile(&server.pps, 0, &settled) && !settled && find_key(drv) >= 0);                     /* live pending commit: untouched */
        lgn_client_close(&link); ppb_server_step(&server, 0); inst_done(&x);
        expect_driver(&a); assert(pps_journal_phase(&server.pps, a.mf.digest) == PP_PHASE_DRIVER_REGISTERED && !pps_refs(&server.pps, a.mf.digest));
        assert(!pps_reconcile(&server.pps, PPS_RECONCILE_AGE_S, &settled) && !settled && find_key(drv) >= 0);       /* younger than the bound */
        fake_utc += PPS_RECONCILE_AGE_S - 1; assert(!pps_reconcile(&server.pps, PPS_RECONCILE_AGE_S, &settled) && !settled && find_key(drv) >= 0);
        fake_utc += 1; assert(!pps_reconcile(&server.pps, PPS_RECONCILE_AGE_S, &settled) && settled == 1 && find_key(drv) < 0);   /* nothing uses the driver: the key goes */
        assert(pps_journal_phase(&server.pps, a.mf.digest) == PP_PHASE_RECONCILED && store_generations("Authored Laser") == 1);    /* the generation stays */
        assert(!pps_reconcile(&server.pps, 0, &settled) && !settled);                                                  /* idempotent */
        inst_prepare(&x, &a, 0, "AfterRecovery", 1); inst_same(&x); e = inst_run(&x, 0); assert(!e && pps_refs(&server.pps, a.mf.digest) == 1); inst_done(&x); expect_driver(&a);
        puts("P6 recovery: an abandoned registration is reconciled after the consent lifetime, never while pending; the key goes, the generation stays PASS");

        /* A printer references the generation (its PRINTER_CREATED fence was lost): the journal is repaired, the registry untouched. */
        world_reset(); fake_utc = (int64_t)time(NULL); server.pps.env.utc = t_utc;
        inst_prepare(&x, &a, 0, "Kept", 1); assert(!inst_run(&x, 0)); inst_done(&x);
        { char t[300]; snprintf(t, sizeof(t), "%s/journal", state); assert(!unlink(t)); }
        journal_line(PP_PHASE_PUBLISHED, a.mf.digest, 1000, fake_utc - 5000); journal_line(PP_PHASE_DRIVER_REGISTERED, a.mf.digest, 1000, fake_utc - 5000);
        unsigned writes = reg_writes;
        assert(!pps_reconcile(&server.pps, 0, &settled) && settled == 1 && reg_writes == writes && find_key(drv) >= 0);
        assert(pps_journal_phase(&server.pps, a.mf.digest) == PP_PHASE_PRINTER_CREATED && pps_refs(&server.pps, a.mf.digest) == 1); expect_driver(&a);
        puts("P6 recovery: a group whose printer exists gets its journal repaired, the registry is untouched PASS");

        /* A generation that cannot be read (never published) stays open and is reported: nothing is guessed. */
        journal_line(PP_PHASE_DRIVER_REGISTERED, a2.mf.digest, 1000, fake_utc - 10000);
        assert(pps_reconcile(&server.pps, 0, &settled) < 0 && !settled && pps_journal_phase(&server.pps, a2.mf.digest) == PP_PHASE_DRIVER_REGISTERED && find_key(drv) >= 0);
        puts("P6 recovery: a group whose generation cannot be read stays open and is reported (repair needed), nothing guessed PASS");

        /* Another generation of the model is in use: an abandoned Replace must not leave the key describing the wrong files. */
        world_reset(); fake_utc = (int64_t)time(NULL); server.pps.env.utc = t_utc;
        inst_prepare(&x, &a, 0, "InUse", 1); assert(!inst_run(&x, 0)); inst_done(&x);
        { struct pp_store_ops so = {NULL, mem_now, mem_poll}; struct pp_store_result sr; uint8_t nonce[16] = {0x77};
          assert(!pp_store_put(store, nonce, a2.package, NULL, &so, &sr)); }
        { struct pp_reg_key k; assert(!pp_reg_driver(&a2.md, a2.md.model, &k) && !ppb_reg_put(&fake_remote, &k)); }
        expect_driver(&a2);                                            /* the key was overwritten by the abandoned registration */
        journal_line(PP_PHASE_PUBLISHED, a2.mf.digest, 1000, fake_utc - 5000);
        journal_line(PP_PHASE_DRIVER_REGISTERED, a2.mf.digest, 1000, fake_utc - 5000);
        assert(!pps_reconcile(&server.pps, PPS_RECONCILE_AGE_S, &settled) && settled == 1);
        expect_driver(&a);                                             /* re-registered from the generation a printer uses */
        assert(pps_journal_phase(&server.pps, a2.mf.digest) == PP_PHASE_RECONCILED && pps_refs(&server.pps, a.mf.digest) == 1);
        puts("P6 recovery: an abandoned Replace re-registers the key from the generation a printer uses PASS");

        /* A refused registry effect leaves the group open; the next pass settles it. A printer-less crash after PUBLISHED is settled too. */
        world_reset(); fake_utc = (int64_t)time(NULL); server.pps.env.utc = t_utc;
        abandoned_commit(&x, &a, "Fails", &link, 0); inst_done(&x); fake_utc += 1000;
        reg_fail_op = W32R_DELETE_KEY; assert(pps_reconcile(&server.pps, 0, &settled) < 0 && !settled && find_key(drv) >= 0 && pps_journal_phase(&server.pps, a.mf.digest) == PP_PHASE_DRIVER_REGISTERED);
        reg_fail_op = 0; assert(!pps_reconcile(&server.pps, 0, &settled) && settled == 1 && find_key(drv) < 0);
        puts("P6 recovery: a refused registry effect leaves the group open, the next pass settles it PASS");

        /* Startup compaction keeps only the open groups; the pass is the service's own (ppb_server_recover). */
        world_reset(); fake_utc = (int64_t)time(NULL); server.pps.env.utc = t_utc;
        inst_prepare(&x, &a, 0, "Closed", 1); assert(!inst_run(&x, 0)); inst_done(&x);                 /* PUBLISHED, DRIVER_REGISTERED, PRINTER_CREATED */
        assert(journal_lines() == 3);
        journal_line(PP_PHASE_DRIVER_REGISTERED, a2.mf.digest, 1000, fake_utc - 5000);                 /* an open group whose generation is missing */
        assert(!pps_journal_compact(&server.pps) && journal_lines() == 1 && pps_journal_phase(&server.pps, a.mf.digest) == 0 &&
               pps_journal_phase(&server.pps, a2.mf.digest) == PP_PHASE_DRIVER_REGISTERED);
        assert(ppb_server_recover(&server) < 0 && server.startup_open && journal_lines() == 1);      /* unreadable group: reported, retried */
        puts("P6 recovery: startup compaction drops closed groups, keeps open ones; an unreadable group is reported and retried PASS");
        server.pps.env.utc = NULL; world_reset();
    }
    /* P6: Keep/Replace, in-use pinning and reference-safe removal. */
    world_reset(); inst_prepare(&x, &a, 0, "First", 1); assert(!inst_run(&x, 0)); inst_done(&x);
    inst_prepare(&x, &a2, 0, "Second", 1); x.q.existing = PP_EXISTING_DIFFERENT; memcpy(x.q.existing_digest, a.mf.digest, 32);
    e = inst_run(&x, 0); assert(e == -EINVAL && created == 1);                       /* a different driver needs an answer */
    x.q.answer = PP_ANSWER_REPLACE; e = inst_run(&x, 0); assert(e == -EBUSY && created == 1);   /* in use by "First" */
    x.q.answer = PP_ANSWER_KEEP; e = inst_run(&x, 0); assert(!e && created == 2); expect_driver(&a);   /* keep: the installed generation */
    inst_done(&x);
    { struct ppc c; current = 0; ppc_init(&c, &client_sys);
      assert(ppc_remove(&c, a.mf.digest, "Nobody") == -ENOENT);
      ppc_close(&c); }
    { struct ppc c; current = 0; ppc_init(&c, &client_sys); assert(!ppc_remove(&c, a.mf.digest, "First") && !ppc_remove(&c, a.mf.digest, "Second") && ppc_remove(&c, a.mf.digest, "Second") == -ENOENT);
      assert(!pps_refs(&server.pps, a.mf.digest)); ppc_close(&c); }
    inst_prepare(&x, &a2, 0, "Third", 1); x.q.existing = PP_EXISTING_DIFFERENT; memcpy(x.q.existing_digest, a.mf.digest, 32); x.q.answer = PP_ANSWER_REPLACE;
    e = inst_run(&x, 0); assert(!e && x.result.replaced && store_generations("Authored Laser") == 2); expect_driver(&a2); inst_done(&x);
    puts("P6 Keep/Replace: answer required, replace of an in-use driver EBUSY, keep, release by the owner, replace then succeeds PASS");

    /* P5: signature policy read from the registry (Windows 98 Driver Signing), applied by the broker. */
    world_reset(); set_policy(2); inst_prepare(&x, &a, 0, "Blocked", 1);
    e = inst_run(&x, 0); assert(e == -EPERM && x.reply.action == PP_BLOCK && x.reply.policy == 2 && !created && !store_generations("Authored Laser")); inst_done(&x);
    set_policy(1); inst_prepare(&x, &a, 0, "Warned", 1);
    e = inst_run(&x, 0); assert(e == -EAGAIN && x.reply.action == PP_WARN && x.reply.policy == 1 && !created); inst_done(&x);
    world_reset(); set_policy(1); inst_prepare(&x, &a, 0, "Continued", 1); e = inst_run(&x, 1); assert(!e && created == 1); inst_done(&x);
    world_reset(); set_policy(0); inst_prepare(&x, &a2, 0, "Allowed", 1); e = inst_run(&x, 0); assert(!e && x.reply.action == PP_ALLOW); inst_done(&x);
    puts("P5 signature policy through the registry: 2 blocks (EPERM), 1 warns (EAGAIN) until acknowledged, 0 allows PASS");

    /* P8: logoff before the commit and registry failures leave nothing. */
    world_reset(); inst_prepare(&x, &a, 0, "Logoff", 1); sess[0].active = 0; e = inst_run(&x, 0); assert(e < 0 && !created && !reg_writes && !store_generations("Authored Laser")); sess[0].active = 1; inst_done(&x);
    world_reset(); inst_prepare(&x, &a, 0, "RegDenied", 1); reg_fail_op = W32R_CREATE; e = inst_run(&x, 0);
    assert(e == -EACCES && !created && find_key("System\\CurrentControlSet\\Control\\Print\\Environments\\Windows 4.0\\Drivers\\Authored Laser") < 0); reg_fail_op = 0; inst_done(&x);
    world_reset(); inst_prepare(&x, &a, 0, "HalfKey", 1); reg_fail_op = W32R_SET; e = inst_run(&x, 0);
    assert(e == -EACCES && !created && find_key("System\\CurrentControlSet\\Control\\Print\\Environments\\Windows 4.0\\Drivers\\Authored Laser") < 0); reg_fail_op = 0; inst_done(&x);
    puts("P8 lifetime: logoff before the commit, registry refusal and a failure mid-key leave no printer, no driver key, no generation PASS");

    /* P8: the broker writes nothing but the driver key (adapter bound). */
    assert(ppb_reg_path_allowed(PP_REG_DRIVERS "\\Model") == 0 && ppb_reg_path_allowed(PP_REG_DRIVERS) == -EACCES);
    assert(ppb_reg_path_allowed(PP_REG_DRIVERS "\\a\\b") == -EACCES && ppb_reg_path_allowed(PP_REG_PRINTERS "\\x") == -EACCES);
    assert(ppb_reg_path_allowed("Software\\Microsoft\\Windows\\CurrentVersion\\Run\\x") == -EACCES && ppb_reg_path_allowed(PP_REG_MONITORS "\\x") == -EACCES);
    memset(&key, 0, sizeof(key)); strcpy(key.path, PP_REG_PRINTERS "\\Evil"); assert(ppb_reg_put(&fake_remote, &key) == -EACCES && ppb_reg_remove(&fake_remote, PP_REG_PROVIDERS "\\x") == -EACCES);
    assert(ppb_role_of(&(struct ciuki_credential){.session_id = 1, .flags = CIUKI_CRED_INTERACTIVE, .uid = 0}) == PP_ROLE_GUEST);
    puts("P8 registry bound: only Environments\\Windows 4.0\\Drivers\\<name>; Printers, Monitors, Providers, Run keys refused; SYSTEM and sessionless peers are Guest PASS");

    /* P6: startup recovery discards unpublished attempts only. */
    world_reset(); inst_prepare(&x, &a, 0, "R", 1); assert(!inst_run(&x, 0)); inst_done(&x);
    { char t[200]; snprintf(t, sizeof(t), "%s/t-00112233445566778899aabbccddeeff", store); assert(!mkdir(t, 0700)); }
    { unsigned removed = 99; assert(!pps_recover(&server.pps, &removed)); (void)removed; }
    assert(store_generations("Authored Laser") == 1);
    /* The API boundary: the Win32 error code of each broker errno (decision 4; winerror.h values). */
    {
        static const struct { int e; uint32_t w; } map[] = {{0, 0}, {-EACCES, 5}, {-EPERM, 5}, {-EAGAIN, 1237}, {-EBUSY, 3001}, {-ESTALE, 13}, {-EINVAL, 87},
            {-ENOENT, 2}, {-ENAMETOOLONG, 206}, {-ENOMEM, 14}, {-ENOSPC, 112}, {-EEXIST, 1802}, {-ENOSYS, 120}, {-EOPNOTSUPP, 120}, {-ETIMEDOUT, 1460},
            {-ECANCELED, 1223}, {-ESRCH, 1722}, {-EMSGSIZE, 234}, {-E2BIG, 234}, {-EIO, 1117}, {-EPROTO, 31}, {-EFAULT, 31}};
        for (unsigned i = 0; i < sizeof(map) / sizeof(*map); i++) assert(pp_win32_error(map[i].e) == map[i].w && (!map[i].e || pp_win32_error(-map[i].e) == map[i].w));
    }
    puts("P8 API boundary: broker errno to Win32 error codes PASS");
    printf("PASS P1/P2/P6/P8 broker channel\n");
    char cmd[200]; snprintf(cmd, sizeof(cmd), "rm -rf %s", root); assert(!system(cmd));
    destroy(&a); destroy(&a2); destroy(&a3); free(ne_bytes);
    return 0;
}
