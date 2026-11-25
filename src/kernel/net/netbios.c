/* NetBIOS NCB engine over NetBIOS-over-TCP. See netbios.h and
 * docs/validation/fx-bc-nw3.md for the sources (IBM NetBIOS 3.0 NCB
 * semantics, RFC 1001/1002 name, datagram and session services, Microsoft
 * Netbios/NCB documentation, Microsoft NetBT timer defaults).
 * SPDX-License-Identifier: MIT */
#include "netbios.h"
#include <string.h>

enum { K_NONE, K_LISTEN, K_RECV, K_RECVANY, K_DGRECV, K_DGRECVBC, K_RESOLVE };
/* RFC 1002 section 6 B-node registration retry (250 ms x 3); Windows 98
 * MSTCP defaults (Resource Kit chapter 31: NameSrvQueryCount 3,
 * NameSrvQueryTimeout 750 ms, BcastNameQueryCount 3, BcastQueryTimeout
 * 750 ms). RFC 1002 SSN_KEEP_ALIVE_TIMEOUT 60 s. */
#define REG_BCAST_MS 250u
#define REG_BCAST_TRIES 3u
#define WINS_MS 750u
#define WINS_TRIES 3u
#define QUERY_BCAST_MS 750u
#define QUERY_BCAST_TRIES 3u
#define KEEPALIVE_MS 60000u
#define INCOMING_MS 30000u
#define CALL_MS 30000u
#define HANGUP_MS 20000u
/* fx-resolvqual: Windows 98 MSTCP CacheTimeout default, 360,000 ms (Resource
 * Kit chapter 31, "TCP/IP Registry Key Entries": "Specifies how long NetBIOS
 * names are cached ... The default is 360,000 milliseconds (6 minutes)"). */
#define CACHE_MS 360000u
#define WINS_TTL 300000u /* seconds requested from WINS, as NetBT */

static uint64_t now(struct nb_engine *e) { return e->ops.now(e->ops.ctx); }
static void *zalloc(struct nb_engine *e, size_t n) { void *p = e->ops.alloc(e->ops.ctx, n); if (p) memset(p, 0, n); return p; }
static void release(struct nb_engine *e, void *p, size_t n) { if (p) e->ops.release(e->ops.ctx, p, n); }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void wb16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void wb32(uint8_t *p, uint32_t v) { wb16(p, v >> 16); wb16(p + 2, v); }
static void wl16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wl32(uint8_t *p, uint32_t v) { wl16(p, v); wl16(p + 2, v >> 16); }
static bool same(const uint8_t a[NB_NAME], const uint8_t b[NB_NAME]) { return !memcmp(a, b, NB_NAME); }
static bool wildcard(const uint8_t n[NB_NAME]) { return n[0] == '*'; }

/* ---- RFC 1001 14.1 name encoding ---------------------------------------- */
unsigned nb_encode_name(uint8_t *out, unsigned capacity, const uint8_t name[NB_NAME], const char *scope)
{
    if (capacity < 34) return 0;
    out[0] = 32;
    for (unsigned i = 0; i < NB_NAME; i++) {
        out[1 + 2 * i] = (uint8_t)('A' + (name[i] >> 4));
        out[2 + 2 * i] = (uint8_t)('A' + (name[i] & 15));
    }
    unsigned at = 33;
    const char *p = scope ? scope : "";
    while (*p) {
        const char *end = p; while (*end && *end != '.') end++;
        unsigned n = (unsigned)(end - p);
        if (!n || n > 63 || at + n + 2 > capacity) return 0;
        out[at++] = (uint8_t)n; memcpy(out + at, p, n); at += n;
        p = *end ? end + 1 : end;
    }
    if (at + 1 > capacity) return 0;
    out[at++] = 0;
    return at;
}
unsigned nb_decode_name(const uint8_t *in, unsigned bytes, uint8_t name[NB_NAME], const char *scope)
{
    if (bytes < 34 || in[0] != 32) return 0;
    for (unsigned i = 0; i < NB_NAME; i++) {
        unsigned hi = in[1 + 2 * i], lo = in[2 + 2 * i];
        if (hi < 'A' || hi > 'P' || lo < 'A' || lo > 'P') return 0;
        name[i] = (uint8_t)((hi - 'A') << 4 | (lo - 'A'));
    }
    unsigned at = 33;
    const char *p = scope ? scope : "";
    for (;;) {
        if (at >= bytes) return 0;
        unsigned n = in[at++];
        if (!n) break;
        if (n > 63 || at + n > bytes) return 0;
        const char *end = p; while (*end && *end != '.') end++;
        if ((unsigned)(end - p) != n) return 0;
        for (unsigned i = 0; i < n; i++) {
            unsigned a = in[at + i], b = (uint8_t)p[i];
            if (a >= 'a' && a <= 'z') a -= 32;
            if (b >= 'a' && b <= 'z') b -= 32;
            if (a != b) return 0;
        }
        at += n; p = *end ? end + 1 : end;
    }
    return *p ? 0 : at;
}

/* ---- request bookkeeping ------------------------------------------------- */
static void finish(struct nb_engine *e, struct nb_request *r, uint8_t code)
{
    (void)e; r->retcode = code; r->kind = K_NONE; r->next = r->prev = 0; r->complete(r);
}
static void park(struct nb_engine *e, struct nb_request *r, unsigned kind, uint64_t due)
{
    r->kind = kind; r->due = due; r->next = 0; r->prev = 0;
    struct nb_request **at = &e->parked; struct nb_request *last = 0;
    while (*at) { last = *at; at = &(*at)->next; }
    *at = r; r->prev = last;
}
static void unpark(struct nb_engine *e, struct nb_request *r)
{
    if (r->prev) r->prev->next = r->next; else e->parked = r->next;
    if (r->next) r->next->prev = r->prev;
    r->next = r->prev = 0;
}
static void retire(struct nb_engine *e, struct nb_request *r, uint8_t code) { unpark(e, r); finish(e, r, code); }
static void copy_out(struct nb_request *r, const uint8_t *p, uint32_t n)
{
    uint32_t k = n < r->length ? n : r->length;
    if (k) memcpy(r->buffer, p, k);
    r->out_length = k;
}

/* ---- name table ---------------------------------------------------------- */
static struct nb_name *client_name(struct nb_engine *e, struct nb_client *c, const uint8_t name[NB_NAME])
{
    for (unsigned i = 0; i < NB_NAMES; i++)
        if (e->names[i].state != NB_N_FREE && e->names[i].client == c && same(e->names[i].name, name)) return &e->names[i];
    return 0;
}
static struct nb_name *client_number(struct nb_engine *e, struct nb_client *c, uint8_t num)
{
    for (unsigned i = 0; i < NB_NAMES; i++)
        if (e->names[i].state != NB_N_FREE && e->names[i].client == c && e->names[i].num == num) return &e->names[i];
    return 0;
}
static bool usable(const struct nb_name *n) { return n && n->state == NB_N_REGISTERED; }
/* A registered local holder of a name (any client); unique first. */
static struct nb_name *local_holder(struct nb_engine *e, const uint8_t name[NB_NAME])
{
    struct nb_name *group = 0;
    for (unsigned i = 0; i < NB_NAMES; i++) {
        struct nb_name *n = &e->names[i];
        if (!usable(n) || !same(n->name, name)) continue;
        if (!n->group) return n;
        if (!group) group = n;
    }
    return group;
}
/* fx-bc-nw6: node types (RFC 1001 10.0; Windows 98 Resource Kit, "Changing
 * TCP/IP Node Types"): b-node broadcasts, p-node asks WINS only, m-node
 * broadcasts then asks WINS, h-node asks WINS then broadcasts. */
static unsigned node_type(const struct nb_engine *e)
{
    unsigned n = e->config.node;
    return n == 1 || n == 2 || n == 4 || n == 8 ? n : e->config.wins_count ? 8 : 1;
}
/* RFC 1002 4.2.1.3 NB_FLAGS ONT: 00 B, 01 P, 10 M; Microsoft uses 11 for H. */
static unsigned ont_flags(const struct nb_engine *e)
{
    unsigned n = node_type(e);
    return n == 2 ? 0x2000u : n == 4 ? 0x4000u : n == 8 ? 0x6000u : 0;
}
/* Name service phase (0 WINS, 1 broadcast) of a step, -1 after the last. */
static int node_phase(const struct nb_engine *e, unsigned step)
{
    unsigned node = node_type(e), n = 0; uint8_t order[3];
    if (node == 1 || node == 4) order[n++] = 1;
    if (node != 1 && e->config.wins_count) order[n++] = 0;
    if (node == 8) order[n++] = 1;
    return step < n ? order[step] : -1;
}
static unsigned name_flags(struct nb_engine *e, const struct nb_name *n)
{
    unsigned flags = (n->group ? 0x8000u : 0) | ont_flags(e); /* G, ONT */
    if (n->state == NB_N_REGISTERED) flags |= 0x0400u; /* ACT */
    if (n->state == NB_N_DEREGISTERED) flags |= 0x1000u;
    if (n->state == NB_N_CONFLICT) flags |= 0x0800u;
    return flags;
}

/* ---- name service packets (RFC 1002 4.2) --------------------------------- */
static unsigned header(uint8_t *p, uint16_t trn, unsigned flags, unsigned qd, unsigned an, unsigned ar)
{
    memset(p, 0, 12); wb16(p, trn); wb16(p + 2, flags); wb16(p + 4, qd); wb16(p + 6, an); wb16(p + 10, ar);
    return 12;
}
static unsigned question(struct nb_engine *e, uint8_t *p, unsigned at, unsigned cap, const uint8_t name[NB_NAME], unsigned type)
{
    unsigned n = nb_encode_name(p + at, cap - at, name, e->config.scope);
    if (!n || at + n + 4 > cap) return 0;
    at += n; wb16(p + at, type); wb16(p + at + 2, 1); return at + 4;
}
/* Registration (opcode 5), release (6) and refresh (8): question + NB RR. */
static void name_request(struct nb_engine *e, struct nb_name *n, unsigned opcode, uint32_t to)
{
    if (!e->config.up) return;
    uint8_t p[200]; bool broadcast = to == e->config.broadcast;
    unsigned at = header(p, n->trn, opcode << 11 | (opcode == 6 && !broadcast ? 0 : 0x0100) | (broadcast ? 0x0010 : 0), 1, 0, 1);
    at = question(e, p, at, sizeof(p), n->name, 0x20);
    if (!at || at + 18 > sizeof(p)) return;
    p[at] = 0xc0; p[at + 1] = 12; wb16(p + at + 2, 0x20); wb16(p + at + 4, 1);
    wb32(p + at + 6, opcode == 6 ? 0 : WINS_TTL); wb16(p + at + 10, 6);
    wb16(p + at + 12, (n->group ? 0x8000u : 0) | ont_flags(e));
    memcpy(p + at + 14, &e->config.address, 4);
    e->ops.udp_send(e->ops.ctx, to, NB_NAME_PORT, NB_NAME_PORT, p, at + 18);
    e->xmit++;
}
static void register_send(struct nb_engine *e, struct nb_name *n)
{
    uint32_t to = n->phase == 0 ? e->config.wins[n->server] : e->config.broadcast;
    n->due = now(e) + (n->phase == 0 ? WINS_MS : REG_BCAST_MS);
    name_request(e, n, 5, to);
}
static void name_release(struct nb_engine *e, struct nb_name *n)
{
    if (!n->network || n->state != NB_N_REGISTERED) return;
    /* A group name held by another local client stays registered. */
    for (unsigned i = 0; i < NB_NAMES; i++) {
        struct nb_name *o = &e->names[i];
        if (o != n && usable(o) && same(o->name, n->name)) return;
    }
    n->trn = ++e->trn;
    if (n->registered_with) name_request(e, n, 6, n->registered_with);
    if (node_type(e) != 2) name_request(e, n, 6, e->config.broadcast); /* p-node never broadcasts */
}
static void cache_put(struct nb_engine *e, const uint8_t name[NB_NAME], bool group, const uint32_t *a, unsigned count)
{
    struct nb_cache *slot = 0;
    for (unsigned i = 0; i < NB_CACHE; i++) {
        struct nb_cache *c = &e->cache[i];
        if (same(c->name, name) && c->expires) { if (c->preloaded) return; slot = c; break; }   /* #PRE wins over answers */
        if (!c->preloaded && (!slot || c->expires < slot->expires)) slot = c;
    }
    if (!slot) return;
    memcpy(slot->name, name, NB_NAME); slot->group = group;
    slot->count = count > 8 ? 8 : count; memcpy(slot->addresses, a, slot->count * 4);
    slot->expires = now(e) + CACHE_MS;
}
static struct nb_cache *cache_get(struct nb_engine *e, const uint8_t name[NB_NAME])
{
    uint64_t t = now(e);
    for (unsigned i = 0; i < NB_CACHE; i++)
        if (e->cache[i].expires > t && same(e->cache[i].name, name)) return &e->cache[i];
    return 0;
}
static void cache_drop(struct nb_engine *e, const uint8_t name[NB_NAME])
{
    for (unsigned i = 0; i < NB_CACHE; i++) if (same(e->cache[i].name, name) && !e->cache[i].preloaded) e->cache[i].expires = 0;
}
/* fx-bc-net7 (NW-6): NBTSTAT -R, "purge and preload of the NBT Remote Cache
 * Name Table": every cached answer and the previous preload go, then the
 * LMHOSTS #PRE records (struct nb_preload) become permanent. A
 * repeated name keeps its first line, as LMHOSTS lookups do. */
static void do_preload(struct nb_engine *e, struct nb_request *r)
{
    const unsigned record = sizeof(struct nb_preload);
    if (r->length % record || r->length / record > NB_PRELOAD_MAX) { finish(e, r, NB_BUFLEN); return; }
    unsigned count = r->length / record;
    for (unsigned k = 0; k < count; k++) {
        struct nb_preload p; memcpy(&p, r->buffer + k * record, record);
        if (!p.address || p.address == 0xffffffffu || p.group > 1 || wildcard(p.name) || !p.name[0]) { finish(e, r, NB_ILLNN); return; }
    }
    memset(e->cache, 0, sizeof(e->cache));
    unsigned loaded = 0;
    for (unsigned k = 0; k < count; k++) {
        struct nb_preload p; memcpy(&p, r->buffer + k * record, record);
        bool seen = false;
        for (unsigned i = 0; i < loaded; i++) if (same(e->cache[i].name, p.name)) seen = true;
        if (seen) continue;
        struct nb_cache *c = &e->cache[loaded++];
        memcpy(c->name, p.name, NB_NAME); c->group = p.group != 0; c->addresses[0] = p.address; c->count = 1;
        c->expires = UINT64_MAX; c->preloaded = true;
    }
    r->out_num = (uint8_t)loaded;
    finish(e, r, NB_GOODRET);
}

/* ---- name queries (in the node type's order) ----------------------------- */
static void query_send(struct nb_engine *e, struct nb_query *q)
{
    uint8_t p[200]; uint32_t to; unsigned ms;
    if (q->nbstat) { to = q->target; ms = WINS_MS; }
    else if (q->phase == 0) { to = e->config.wins[q->server]; ms = WINS_MS; }
    else { to = e->config.broadcast; ms = QUERY_BCAST_MS; }
    q->due = now(e) + ms;
    if (!e->config.up) return;
    bool broadcast = !q->nbstat && q->phase == 1;
    unsigned at = header(p, q->trn, (q->nbstat ? 0 : 0x0100) | (broadcast ? 0x0010 : 0), 1, 0, 0);
    static const uint8_t star[NB_NAME] = {'*'};
    at = question(e, p, at, sizeof(p), q->nbstat ? star : q->name, q->nbstat ? 0x21 : 0x20);
    if (at) { e->ops.udp_send(e->ops.ctx, to, NB_NAME_PORT, NB_NAME_PORT, p, at); e->xmit++; }
}
static void resolved(struct nb_engine *e, struct nb_request *r, struct nb_query *q);
static void query_finish(struct nb_engine *e, struct nb_query *q)
{
    q->done = true;
    if (q->found && !q->nbstat) cache_put(e, q->name, q->group, q->addresses, q->count);
    for (struct nb_request *r = e->parked, *next; r; r = next) {
        next = r->next;
        if (r->kind == K_RESOLVE && r->object == q) { unpark(e, r); r->object = 0; resolved(e, r, q); }
    }
    q->used = false;
}
static struct nb_query *query_start(struct nb_engine *e, const uint8_t name[NB_NAME], bool nbstat, uint32_t target)
{
    for (unsigned i = 0; i < NB_QUERIES; i++) {
        struct nb_query *q = &e->queries[i];
        if (q->used && !q->done && q->nbstat == nbstat && same(q->name, name) && (!nbstat || q->target == target)) return q;
    }
    for (unsigned i = 0; i < NB_QUERIES; i++) {
        struct nb_query *q = &e->queries[i];
        if (q->used) continue;
        memset(q, 0, sizeof(*q)); q->used = true; q->nbstat = nbstat; q->target = target;
        memcpy(q->name, name, NB_NAME); q->trn = ++e->trn;
        q->phase = nbstat ? 0 : (uint8_t)node_phase(e, 0);
        q->tries = nbstat || q->phase == 0 ? WINS_TRIES : QUERY_BCAST_TRIES;
        query_send(e, q);
        return q;
    }
    return 0;
}
/* The node type's next phase; false after the last one. */
static bool query_next(struct nb_engine *e, struct nb_query *q)
{
    int phase = node_phase(e, ++q->step);
    if (phase < 0) return false;
    q->phase = (uint8_t)phase; q->server = 0; q->tries = phase == 0 ? WINS_TRIES : QUERY_BCAST_TRIES;
    query_send(e, q); return true;
}
static void query_timeout(struct nb_engine *e, struct nb_query *q)
{
    if (--q->tries) { query_send(e, q); return; }
    if (!q->nbstat && q->phase == 0 && ++q->server < e->config.wins_count) { q->tries = WINS_TRIES; query_send(e, q); return; }
    /* A broadcast group query that collected answers is complete. */
    if (!q->nbstat && !q->found && query_next(e, q)) return;
    query_finish(e, q);
}
/* Resolve for a parked request: local names, the cache, then a query. */
static void resolve(struct nb_engine *e, struct nb_request *r, const uint8_t name[NB_NAME], bool nbstat, uint32_t target)
{
    struct nb_query *q = 0;
    if (!nbstat) {
        struct nb_name *local = local_holder(e, name);
        struct nb_cache *c = local ? 0 : cache_get(e, name);
        if (local || c) {
            struct nb_query *a = &e->answer;
            memset(a, 0, sizeof(*a)); memcpy(a->name, name, NB_NAME); a->found = true;
            if (local) { a->group = local->group; a->count = 1; a->addresses[0] = e->config.address; }
            else { a->group = c->group; a->count = c->count; memcpy(a->addresses, c->addresses, c->count * 4); }
            resolved(e, r, a); return;
        }
    }
    if (!nbstat && node_phase(e, 0) < 0) {
        /* A p-node without WINS servers has no name service to ask. */
        struct nb_query *a = &e->answer;
        memset(a, 0, sizeof(*a)); memcpy(a->name, name, NB_NAME); resolved(e, r, a); return;
    }
    q = query_start(e, name, nbstat, target);
    if (!q) { finish(e, r, NB_NORES); return; }
    r->object = q; park(e, r, K_RESOLVE, 0);
}

/* ---- sessions ------------------------------------------------------------ */
static struct nb_session *session_lsn(struct nb_engine *e, struct nb_client *c, uint8_t lsn)
{
    for (unsigned i = 0; i < NB_SESSIONS; i++)
        if (e->sessions[i].state != NB_S_FREE && e->sessions[i].client == c && e->sessions[i].lsn == lsn) return &e->sessions[i];
    return 0;
}
static struct nb_session *session_conn(struct nb_engine *e, uint32_t conn)
{
    for (unsigned i = 0; i < NB_SESSIONS; i++)
        if (e->sessions[i].state != NB_S_FREE && e->sessions[i].has_conn && e->sessions[i].conn == conn) return &e->sessions[i];
    return 0;
}
static unsigned client_sessions(struct nb_engine *e, struct nb_client *c)
{
    unsigned n = 0;
    for (unsigned i = 0; i < NB_SESSIONS; i++) if (e->sessions[i].state != NB_S_FREE && e->sessions[i].client == c) n++;
    return n;
}
static struct nb_session *session_new(struct nb_engine *e, struct nb_client *c, struct nb_name *n)
{
    if (client_sessions(e, c) >= c->max_sessions) return 0;
    struct nb_session *s = 0;
    for (unsigned i = 0; i < NB_SESSIONS && !s; i++) if (e->sessions[i].state == NB_S_FREE) s = &e->sessions[i];
    if (!s) return 0;
    uint8_t lsn = c->next_lsn;
    for (unsigned tries = 0; tries < 254; tries++) {
        if (!lsn || lsn == 255) lsn = 1;
        if (!session_lsn(e, c, lsn)) break;
        lsn++;
    }
    memset(s, 0, sizeof(*s)); s->client = c; s->name = n; s->lsn = lsn; c->next_lsn = (uint8_t)(lsn + 1);
    s->state = NB_S_CALLING; s->keepalive = now(e) + KEEPALIVE_MS;
    return s;
}
static void name_free(struct nb_engine *e, struct nb_name *n);
static bool name_busy(struct nb_engine *e, const struct nb_name *n)
{
    for (unsigned i = 0; i < NB_SESSIONS; i++)
        if (e->sessions[i].state != NB_S_FREE && e->sessions[i].name == n) return true;
    return false;
}
static void session_free(struct nb_engine *e, struct nb_session *s)
{
    for (struct nb_msg *m = s->rx_head, *next; m; m = next) { next = m->next; release(e, m, sizeof(*m) + m->length); }
    if (s->partial) release(e, s->partial, sizeof(*s->partial) + s->partial->length);
    if (s->has_conn) e->ops.tcp_close(e->ops.ctx, s->conn, s->state != NB_S_CLOSED);
    if (s->peer) s->peer->peer = 0;
    struct nb_name *n = s->name;
    memset(s, 0, sizeof(*s));
    if (n && n->state == NB_N_DEREGISTERED && !name_busy(e, n)) name_free(e, n);
}
static void pump_local(struct nb_engine *e, struct nb_session *s);
static void deliver(struct nb_engine *e, struct nb_session *s);
/* Remote close, peer hangup or abort: queued data stays receivable. */
static void session_lost(struct nb_engine *e, struct nb_session *s, bool aborted)
{
    if (s->state == NB_S_FREE || s->state == NB_S_CLOSED || s->state == NB_S_ABORTED) return;
    uint8_t code = aborted ? NB_SABORT : NB_SCLOSED;
    s->state = aborted ? NB_S_ABORTED : NB_S_CLOSED;
    if (s->has_conn) { e->ops.tcp_close(e->ops.ctx, s->conn, aborted); s->has_conn = false; }
    if (s->peer) {
        struct nb_session *p = s->peer; s->peer = 0; p->peer = 0;
        session_lost(e, p, aborted);
    }
    while (s->sends) { struct nb_request *r = s->sends; s->sends = r->next; finish(e, r, code); }
    if (s->hangup) { struct nb_request *h = s->hangup; s->hangup = 0; h->out_lsn = s->lsn; finish(e, h, NB_GOODRET); s->reported = true; }
    deliver(e, s);
}
static uint8_t session_report(struct nb_session *s) { return s->state == NB_S_ABORTED ? NB_SABORT : NB_SCLOSED; }

/* Message delivery to RECV (by LSN) before RECVANY (by name number). */
static bool deliver_one(struct nb_engine *e, struct nb_session *s, struct nb_request *r)
{
    struct nb_msg *m = s->rx_head;
    r->out_lsn = s->lsn; r->out_num = s->name ? s->name->num : 0;
    if (!m) { s->reported = true; retire(e, r, session_report(s)); return true; }
    uint32_t left = m->length - m->offset, n = left < r->length ? left : r->length;
    if (n) memcpy(r->buffer, m->data + m->offset, n);
    r->out_length = n; m->offset += n;
    uint8_t code = NB_GOODRET;
    if (m->offset < m->length) code = NB_INCOMP;
    else {
        s->rx_head = m->next; if (!s->rx_head) s->rx_tail = 0;
        s->rx_bytes -= m->length; release(e, m, sizeof(*m) + m->length);
    }
    retire(e, r, code);
    return true;
}
static void deliver(struct nb_engine *e, struct nb_session *s)
{
    for (;;) {
        bool open = s->state == NB_S_ESTABLISHED;
        if (!s->rx_head && open) break;
        if (!s->rx_head && s->reported) break;
        struct nb_request *pick = 0;
        for (struct nb_request *r = e->parked; r && !pick; r = r->next)
            if (r->kind == K_RECV && r->client == s->client && r->lsn == s->lsn) pick = r;
        for (struct nb_request *r = e->parked; r && !pick; r = r->next)
            if (r->kind == K_RECVANY && r->client == s->client && (r->num == 0xff || (s->name && r->num == s->name->num))) pick = r;
        if (!pick) break;
        bool closing = !s->rx_head;
        deliver_one(e, s, pick);
        if (closing) {
            /* Report the end to every other pending RECV on this LSN too. */
            for (struct nb_request *r = e->parked, *next; r; r = next) {
                next = r->next;
                if (r->kind == K_RECV && r->client == s->client && r->lsn == s->lsn) { r->out_lsn = s->lsn; retire(e, r, session_report(s)); }
            }
            session_free(e, s); return;
        }
    }
    if (s->rx_bytes < NB_WINDOW) {
        if (s->input_blocked && s->has_conn) { s->input_blocked = false; e->ops.tcp_resume(e->ops.ctx, s->conn); }
        for (unsigned i = 0; i < NB_SESSIONS; i++)
            if (e->sessions[i].state == NB_S_ESTABLISHED && e->sessions[i].peer == s && e->sessions[i].sends) pump_local(e, &e->sessions[i]);
    }
}
static void queue_message(struct nb_session *s, struct nb_msg *m)
{
    m->next = 0;
    if (s->rx_tail) s->rx_tail->next = m; else s->rx_head = m;
    s->rx_tail = m; s->rx_bytes += m->length;
}
static void pump_local(struct nb_engine *e, struct nb_session *s)
{
    while (s->sends) {
        struct nb_request *r = s->sends; struct nb_session *p = s->peer;
        if (!p) break;
        if (p->rx_head && p->rx_bytes + r->length > NB_WINDOW) return;
        struct nb_msg *m = zalloc(e, sizeof(*m) + r->length);
        if (!m) return;
        m->length = r->length; if (r->length) memcpy(m->data, r->buffer, r->length);
        s->sends = r->next; s->last_tx = now(e);
        if (s->sends && s->sto) s->sends->due = now(e) + (uint64_t)s->sto * 500u;
        queue_message(p, m); finish(e, r, NB_GOODRET);
        deliver(e, p);
        if (s->state != NB_S_ESTABLISHED) return;
    }
    if (!s->sends && s->hangup) {
        struct nb_request *h = s->hangup; s->hangup = 0;
        struct nb_session *p = s->peer;
        if (p) { s->peer = 0; p->peer = 0; session_lost(e, p, false); }
        h->out_lsn = s->lsn; session_free(e, s); finish(e, h, NB_GOODRET);
    }
}
static void pump_tcp(struct nb_engine *e, struct nb_session *s)
{
    while (s->sends && s->has_conn) {
        struct nb_request *r = s->sends;
        uint8_t h[4] = {0, (uint8_t)(r->length >> 16 & 1), (uint8_t)(r->length >> 8), (uint8_t)r->length};
        while (r->sent < 4u + r->length) {
            const uint8_t *p = r->sent < 4 ? h + r->sent : r->buffer + (r->sent - 4);
            unsigned n = r->sent < 4 ? 4 - r->sent : r->length - (r->sent - 4);
            int k = e->ops.tcp_send(e->ops.ctx, s->conn, p, n);
            if (k < 0) { session_lost(e, s, true); return; }
            if (!k) return;
            r->sent += (unsigned)k; s->last_tx = now(e);
        }
        s->sends = r->next; e->xmit++; finish(e, r, NB_GOODRET);
        if (s->sends && s->sto) s->sends->due = now(e) + (uint64_t)s->sto * 500u;
    }
    if (!s->sends && s->hangup && s->state == NB_S_ESTABLISHED) {
        struct nb_request *h = s->hangup; s->hangup = 0;
        s->state = NB_S_CLOSED; /* graceful close in session_free */
        h->out_lsn = s->lsn; session_free(e, s); finish(e, h, NB_GOODRET);
    }
}
static void arm(struct nb_engine *e, struct nb_session *s)
{
    /* ncb_sto (500 ms units) runs from when a send becomes the active one. */
    if (s->state != NB_S_FREE && s->sends && s->sto && !s->sends->due) s->sends->due = now(e) + (uint64_t)s->sto * 500u;
}
static void pump(struct nb_engine *e, struct nb_session *s)
{
    arm(e, s);
    if (s->local) pump_local(e, s); else pump_tcp(e, s);
    arm(e, s);
}
static struct nb_request *listen_for(struct nb_engine *e, const uint8_t called[NB_NAME], const uint8_t calling[NB_NAME], unsigned *why)
{
    bool listening = false;
    for (struct nb_request *r = e->parked; r; r = r->next) {
        if (r->kind != K_LISTEN || !same(r->name, called)) continue;
        struct nb_name *n = client_name(e, r->client, r->name);
        if (!usable(n)) continue;
        listening = true;
        if (wildcard(r->callname) || same(r->callname, calling)) return r;
    }
    *why = listening ? 0x81 : 0x80; /* RFC 1002 4.3.4 */
    return 0;
}
static struct nb_session *accept_listen(struct nb_engine *e, struct nb_request *l, const uint8_t calling[NB_NAME])
{
    struct nb_name *n = client_name(e, l->client, l->name);
    struct nb_session *s = session_new(e, l->client, n);
    if (!s) return 0;
    memcpy(s->remote, calling, NB_NAME); s->rto = l->rto; s->sto = l->sto; s->state = NB_S_ESTABLISHED;
    unpark(e, l); l->out_lsn = s->lsn; memcpy(l->out_callname, calling, NB_NAME); l->out_num = n->num;
    return s;
}

/* ---- datagram service (RFC 1002 4.4) ------------------------------------- */
static void permanent_name(struct nb_engine *e, uint8_t out[NB_NAME])
{ memset(out, 0, NB_NAME); memcpy(out + 10, e->config.mac, 6); }
static void deliver_datagram(struct nb_engine *e, bool broadcast, const uint8_t source[NB_NAME], const uint8_t dest[NB_NAME],
                             const uint8_t *data, unsigned n)
{
    for (struct nb_request *r = e->parked, *next; r; r = next) {
        next = r->next;
        if (broadcast) {
            if (r->kind != K_DGRECVBC) continue;
        } else {
            if (r->kind != K_DGRECV) continue;
            struct nb_name *holder = client_name(e, r->client, dest);
            if (!usable(holder) || (r->num != 0xff && r->num != holder->num)) continue;
            /* One copy per client environment. */
            bool earlier = false;
            for (struct nb_request *q = e->parked; q != r; q = q->next)
                if (q->kind == K_DGRECV && q->client == r->client && q->step == 1) earlier = true;
            if (earlier) continue;
            r->out_num = holder->num;
        }
        r->step = 1;
    }
    for (struct nb_request *r = e->parked, *next; r; r = next) {
        next = r->next;
        if (r->step != 1 || (r->kind != K_DGRECV && r->kind != K_DGRECVBC)) continue;
        r->step = 0; copy_out(r, data, n); memcpy(r->out_callname, source, NB_NAME);
        retire(e, r, n > r->length ? NB_INCOMP : NB_GOODRET);
    }
}
static void datagram_send(struct nb_engine *e, unsigned type, const uint8_t source[NB_NAME], const uint8_t dest[NB_NAME],
                          const uint8_t *data, unsigned n, uint32_t to)
{
    if (!e->config.up) return;
    uint8_t p[14 + 2 * 98 + NB_MAX_DATAGRAM];
    p[0] = (uint8_t)type; p[1] = 0x02; wb16(p + 2, ++e->datagram_id);
    memcpy(p + 4, &e->config.address, 4); wb16(p + 8, NB_DATAGRAM_PORT); wb16(p + 12, 0);
    unsigned at = 14, k = nb_encode_name(p + at, sizeof(p) - at, source, e->config.scope);
    if (!k) return;
    at += k; k = nb_encode_name(p + at, sizeof(p) - at, dest, e->config.scope);
    if (!k || at + k + n > sizeof(p)) return;
    at += k; memcpy(p + at, data, n); at += n; wb16(p + 10, at - 14);
    e->ops.udp_send(e->ops.ctx, to, NB_DATAGRAM_PORT, NB_DATAGRAM_PORT, p, at); e->xmit++;
}
static bool datagram_source(struct nb_engine *e, struct nb_request *r, uint8_t out[NB_NAME])
{
    if (r->num == 1) { permanent_name(e, out); return true; }
    struct nb_name *n = client_number(e, r->client, r->num);
    if (!usable(n)) return false;
    memcpy(out, n->name, NB_NAME); return true;
}

/* ---- adapter status ------------------------------------------------------ */
static void status_header(struct nb_engine *e, uint8_t *p, const uint8_t mac[6], unsigned names)
{
    memset(p, 0, NB_ADAPTER_STATUS); memcpy(p, mac, 6);
    p[6] = 3; p[8] = 0xfe; /* rev_major 3, Ethernet (as Wine nbt.c) */
    wl32(p + 20, e->xmit); wl32(p + 24, e->recv);
    wl16(p + 40, 255); wl16(p + 42, 255); wl16(p + 44, 255);
    wl16(p + 48, NB_MAX_DATAGRAM); wl16(p + 52, NB_SESSIONS); wl16(p + 54, NB_SESSIONS);
    wl16(p + 56, 0xffff); wl16(p + 58, names);
    unsigned pending = 0;
    for (unsigned i = 0; i < NB_SESSIONS; i++) if (e->sessions[i].state != NB_S_FREE) pending++;
    wl16(p + 50, pending);
}
static void local_status(struct nb_engine *e, struct nb_request *r)
{
    if (r->length < NB_ADAPTER_STATUS) { finish(e, r, NB_BUFLEN); return; }
    unsigned count = 0, room = (r->length - NB_ADAPTER_STATUS) / NB_NAME_BUFFER, written = 0;
    for (unsigned i = 0; i < NB_NAMES; i++) if (e->names[i].state != NB_N_FREE) count++;
    status_header(e, r->buffer, e->config.mac, count);
    for (unsigned i = 0; i < NB_NAMES && written < room; i++) {
        struct nb_name *n = &e->names[i];
        if (n->state == NB_N_FREE) continue;
        uint8_t *b = r->buffer + NB_ADAPTER_STATUS + written * NB_NAME_BUFFER;
        memcpy(b, n->name, NB_NAME); b[16] = n->num;
        b[17] = (uint8_t)((n->group ? 0x80 : 0) | (n->state == NB_N_REGISTERED ? 0x04 : n->state == NB_N_DEREGISTERED ? 0x05 :
                          n->state == NB_N_CONFLICT ? 0x06 : 0x00));
        written++;
    }
    r->out_length = NB_ADAPTER_STATUS + written * NB_NAME_BUFFER;
    finish(e, r, written < count ? NB_INCOMP : NB_GOODRET);
}

/* ---- continuation after name resolution ---------------------------------- */
static void call_connect(struct nb_engine *e, struct nb_session *s, uint32_t ip, uint16_t port)
{
    uint32_t conn = 0;
    s->remote_ip = ip;
    if (e->ops.tcp_connect(e->ops.ctx, ip, port, &conn)) {
        struct nb_request *r = s->call; s->call = 0; memset(s, 0, sizeof(*s)); finish(e, r, NB_NOCALL); return;
    }
    s->has_conn = true; s->conn = conn; s->header_got = s->control_got = 0;
}
static void resolved(struct nb_engine *e, struct nb_request *r, struct nb_query *q)
{
    unsigned command = r->command;
    if (command == NB_ASTAT) {
        if (!r->step) {
            if (!q->found || !q->count) { finish(e, r, NB_CMDTMO); return; }
            r->step = 1; resolve(e, r, r->callname, true, q->addresses[0]); return;
        }
        if (!q->found) { finish(e, r, NB_CMDTMO); return; }
        uint32_t n = q->status_bytes;
        copy_out(r, q->status, n);
        finish(e, r, n > r->length ? NB_INCOMP : NB_GOODRET); return;
    }
    if (command == NB_FINDNAME || command == NB_RESOLVE) {
        if (!q->found || !q->count) { finish(e, r, NB_CMDTMO); return; }
        if (command == NB_RESOLVE) {
            unsigned room = r->length / 4, n = q->count < room ? q->count : room;
            memcpy(r->buffer, q->addresses, n * 4); r->out_length = n * 4; r->out_num = q->group;
            finish(e, r, NB_GOODRET); return;
        }
        uint8_t *h = r->buffer; memset(h, 0, NB_FIND_HEADER);
        unsigned room = (r->length - NB_FIND_HEADER) / NB_FIND_BUFFER, n = q->count < room ? q->count : room;
        wl16(h, n); h[3] = q->group ? 1 : 0;
        for (unsigned i = 0; i < n; i++) {
            uint8_t *b = h + NB_FIND_HEADER + i * NB_FIND_BUFFER; memset(b, 0, NB_FIND_BUFFER);
            b[0] = 14; /* frame header length, as a LAN frame */
            memcpy(b + 3 + 2, &e->config.address, 4); memcpy(b + 9 + 2, &q->addresses[i], 4);
        }
        r->out_length = NB_FIND_HEADER + n * NB_FIND_BUFFER;
        finish(e, r, n < q->count ? NB_BUFLEN : NB_GOODRET); return;
    }
    if (command == NB_DGSEND) {
        uint8_t source[NB_NAME];
        if (!datagram_source(e, r, source)) { finish(e, r, NB_ILLNN); return; }
        bool unique = q->found && !q->group && q->count;
        datagram_send(e, unique ? 0x10 : 0x11, source, r->callname, r->buffer, r->length,
                      unique ? q->addresses[0] : e->config.broadcast);
        finish(e, r, NB_GOODRET); return;
    }
    if (command == NB_CALL) {
        struct nb_session *s = 0;
        for (unsigned i = 0; i < NB_SESSIONS && !s; i++) if (e->sessions[i].call == r) s = &e->sessions[i];
        if (!s) { finish(e, r, NB_CMDCAN); return; }
        if (!q->found || q->group || !q->count) { s->call = 0; memset(s, 0, sizeof(*s)); finish(e, r, NB_NOCALL); return; }
        r->due = now(e) + CALL_MS;
        call_connect(e, s, q->addresses[0], NB_SESSION_PORT);
        return;
    }
    finish(e, r, NB_SYSTEM);
}

/* ---- names --------------------------------------------------------------- */
static void name_registered(struct nb_engine *e, struct nb_name *n, uint32_t wins, uint32_t ttl)
{
    n->state = NB_N_REGISTERED; n->due = 0; n->registered_with = wins;
    n->refresh = wins ? now(e) + (uint64_t)(ttl ? ttl : WINS_TTL) * 500u : 0; /* refresh at TTL/2 */
    struct nb_request *r = n->add; n->add = 0;
    if (r) { r->out_num = n->num; finish(e, r, NB_GOODRET); }
}
static void name_free(struct nb_engine *e, struct nb_name *n)
{
    struct nb_client *c = n->client; uint8_t num = n->num; uint8_t name[NB_NAME];
    memcpy(name, n->name, NB_NAME);
    if (n->state == NB_N_DEREGISTERED) n->state = NB_N_REGISTERED; /* release sees it */
    name_release(e, n);
    memset(n, 0, sizeof(*n));
    for (struct nb_request *r = e->parked, *next; r; r = next) {
        next = r->next;
        if (r->client != c) continue;
        if ((r->kind == K_LISTEN && same(r->name, name)) || ((r->kind == K_DGRECV || r->kind == K_RECVANY || r->kind == K_DGRECVBC) && r->num == num))
            retire(e, r, NB_NAMERR);
    }
}
static void add_name(struct nb_engine *e, struct nb_request *r, bool group)
{
    struct nb_client *c = r->client;
    if (wildcard(r->name) || !r->name[0]) { finish(e, r, NB_NOWILD); return; }
    if (client_name(e, c, r->name)) { finish(e, r, NB_DUPNAME); return; }
    unsigned owned = 0; struct nb_name *slot = 0, *other = 0;
    for (unsigned i = 0; i < NB_NAMES; i++) {
        struct nb_name *n = &e->names[i];
        if (n->state == NB_N_FREE) { if (!slot) slot = n; continue; }
        if (n->client == c) owned++;
        if (same(n->name, r->name)) other = n;
    }
    /* One machine-wide table (Windows 98 VNETBIOS): a unique name held by any
     * local environment, or a unique request for a local group name, is a
     * duplicate in the local name table. */
    if (other && (!group || !other->group)) { finish(e, r, NB_DUPNAME); return; }
    if (owned >= c->max_names || !slot) { finish(e, r, NB_NAMTFUL); return; }
    uint8_t num = c->next_num;
    for (unsigned tries = 0; tries < 253; tries++) {
        if (num < 2 || num == 255) num = 2;
        if (!client_number(e, c, num)) break;
        num++;
    }
    memset(slot, 0, sizeof(*slot)); memcpy(slot->name, r->name, NB_NAME);
    slot->group = group; slot->client = c; slot->num = num; c->next_num = (uint8_t)(num + 1);
    slot->add = r; slot->state = NB_N_REGISTERING;
    if (other && other->state == NB_N_REGISTERED) { slot->network = other->network; name_registered(e, slot, other->registered_with, 0); return; }
    if (!e->config.up) { name_registered(e, slot, 0, 0); return; }
    slot->network = true; slot->trn = ++e->trn;
    int phase = node_phase(e, 0);
    if (phase < 0) { name_registered(e, slot, 0, 0); return; } /* p-node without WINS: local only */
    slot->phase = (uint8_t)phase; slot->server = 0; slot->step = 0;
    slot->tries = slot->phase == 0 ? WINS_TRIES : REG_BCAST_TRIES;
    register_send(e, slot);
}
static void name_timeout(struct nb_engine *e, struct nb_name *n)
{
    if (n->state == NB_N_REGISTERED) {
        /* WINS refresh (RFC 1002 5.1.2.5): repeat at TTL/2. */
        n->trn = ++e->trn; name_request(e, n, 8, n->registered_with);
        n->refresh = now(e) + (uint64_t)WINS_TTL * 500u; return;
    }
    if (n->state != NB_N_REGISTERING) { n->due = 0; return; }
    if (--n->tries) { register_send(e, n); return; }
    if (n->phase == 0 && ++n->server < e->config.wins_count) { n->tries = WINS_TRIES; register_send(e, n); return; }
    /* h-node: WINS silent, broadcast; m-node: no broadcast defence, then
     * register with WINS. After the last phase the name holds locally. */
    int phase = node_phase(e, ++n->step);
    if (phase >= 0) {
        n->phase = (uint8_t)phase; n->server = 0; n->tries = phase == 0 ? WINS_TRIES : REG_BCAST_TRIES;
        register_send(e, n); return;
    }
    name_registered(e, n, 0, 0); /* no defence and no server answer */
}
static void name_conflict(struct nb_engine *e, struct nb_name *n)
{
    struct nb_request *r = n->add; n->add = 0; n->network = false;
    memset(n, 0, sizeof(*n));
    if (r) finish(e, r, NB_INUSE);
}

/* ---- name service input -------------------------------------------------- */
static void respond_query(struct nb_engine *e, const uint8_t *p, unsigned qend, uint32_t from, uint16_t port,
                          const uint8_t name[NB_NAME], unsigned type, bool broadcast)
{
    uint8_t out[1400];
    if (type == 0x20) {
        struct nb_name *n = local_holder(e, name);
        if (!n || !n->network || !e->config.up) return;
        unsigned at = header(out, be16(p), 0x8000 | 0x0400 | (be16(p + 2) & 0x0100), 0, 1, 0);
        memcpy(out + at, p + 12, qend - 4 - 12); at += qend - 4 - 12;
        wb16(out + at, 0x20); wb16(out + at + 2, 1); wb32(out + at + 4, WINS_TTL); wb16(out + at + 8, 6);
        wb16(out + at + 10, name_flags(e, n) & 0xe000u); memcpy(out + at + 12, &e->config.address, 4);
        e->ops.udp_send(e->ops.ctx, from, port, NB_NAME_PORT, out, at + 16); e->xmit++;
        return;
    }
    (void)broadcast;
    if (!wildcard(name) && !local_holder(e, name)) return;
    if (e->ops.port_shared && e->ops.port_shared(e->ops.ctx, NB_NAME_PORT)) return;
    unsigned at = header(out, be16(p), 0x8400, 0, 1, 0);
    memcpy(out + at, p + 12, qend - 4 - 12); at += qend - 4 - 12;
    wb16(out + at, 0x21); wb16(out + at + 2, 1); wb32(out + at + 4, 0);
    unsigned rd = at + 10, count = 0, k = rd + 1;
    for (unsigned i = 0; i < NB_NAMES && k + 18 + 46 <= sizeof(out); i++) {
        struct nb_name *n = &e->names[i];
        if (n->state != NB_N_REGISTERED && n->state != NB_N_DEREGISTERED && n->state != NB_N_CONFLICT) continue;
        memcpy(out + k, n->name, NB_NAME); wb16(out + k + 16, name_flags(e, n)); k += 18; count++;
    }
    out[rd] = (uint8_t)count;
    memset(out + k, 0, 46); memcpy(out + k, e->config.mac, 6); k += 46;
    wb16(out + at + 8, k - rd);
    e->ops.udp_send(e->ops.ctx, from, port, NB_NAME_PORT, out, k); e->xmit++;
}
static void defend(struct nb_engine *e, const uint8_t *p, unsigned bytes, unsigned qend, uint32_t from, uint16_t port,
                   const uint8_t name[NB_NAME])
{
    /* The requester's NB RR follows the question (compressed name). */
    unsigned at = qend;
    if (at + 2 > bytes) return;
    if ((p[at] & 0xc0) == 0xc0) at += 2;
    else { uint8_t other[NB_NAME]; unsigned k = nb_decode_name(p + at, bytes - at, other, e->config.scope); if (!k) return; at += k; }
    if (at + 16 > bytes || be16(p + at) != 0x20 || be16(p + at + 8) < 6) return;
    bool group = (be16(p + at + 10) & 0x8000u) != 0;
    uint32_t address; memcpy(&address, p + at + 12, 4);
    if (address == e->config.address) return;
    struct nb_name *n = local_holder(e, name);
    if (!n || !n->network || (group && n->group)) return;
    uint8_t out[300];
    unsigned o = header(out, be16(p), 0x8000 | 5u << 11 | 0x0400 | 0x0100 | 0x0080 | 6u, 0, 1, 0); /* ACT_ERR */
    memcpy(out + o, p + 12, qend - 4 - 12); o += qend - 4 - 12;
    wb16(out + o, 0x20); wb16(out + o + 2, 1); wb32(out + o + 4, 0); wb16(out + o + 8, 6);
    wb16(out + o + 10, name_flags(e, n) & 0xe000u); memcpy(out + o + 12, &e->config.address, 4);
    e->ops.udp_send(e->ops.ctx, from, port, NB_NAME_PORT, out, o + 16); e->xmit++;
}
static void name_response(struct nb_engine *e, const uint8_t *p, unsigned bytes, uint32_t from, unsigned flags)
{
    uint16_t trn = be16(p); unsigned opcode = flags >> 11 & 15, rcode = flags & 15;
    unsigned an = be16(p + 6), at = 12;
    if (!an) {
        /* A negative query answer without an RR: WINS does not know it. */
        if (opcode || !rcode) return;
        for (unsigned i = 0; i < NB_QUERIES; i++) {
            struct nb_query *q = &e->queries[i];
            if (q->used && !q->done && !q->nbstat && q->trn == trn && q->phase == 0 && from == e->config.wins[q->server]) {
                if (!query_next(e, q)) query_finish(e, q);
            }
        }
        return;
    }
    uint8_t name[NB_NAME]; unsigned k = nb_decode_name(p + at, bytes - at, name, e->config.scope);
    if (!k) return;
    at += k;
    if (at + 10 > bytes) return;
    unsigned type = be16(p + at); uint32_t ttl = be32(p + at + 4); unsigned rd = be16(p + at + 8);
    at += 10;
    if (at + rd > bytes) return;
    if (opcode == 5 || opcode == 7 || opcode == 8 || opcode == 9) {
        for (unsigned i = 0; i < NB_NAMES; i++) {
            struct nb_name *n = &e->names[i];
            if (n->state != NB_N_REGISTERING || n->trn != trn || !same(n->name, name)) continue;
            bool from_wins = n->phase == 0 && from == e->config.wins[n->server];
            if (opcode == 7) { if (from_wins) n->due = now(e) + (uint64_t)(ttl > 60 ? 60 : ttl ? ttl : 1) * 1000u; return; }
            if (!rcode) { if (from_wins) name_registered(e, n, from, ttl); return; }
            if (rcode == 6 || rcode == 7) { name_conflict(e, n); return; }
            if (from_wins) { n->tries = 1; name_timeout(e, n); } /* server error: next server or broadcast */
            return;
        }
        return;
    }
    if (opcode) return;
    for (unsigned i = 0; i < NB_QUERIES; i++) {
        struct nb_query *q = &e->queries[i];
        if (!q->used || q->done || q->trn != trn) continue;
        if (q->nbstat) {
            if (type != 0x21 || from != q->target || rd < 1) return;
            unsigned names = p[at];
            if (1 + names * 18u > rd) return;
            unsigned keep = names < 64 ? names : 64;
            const uint8_t *unit = rd >= 1 + names * 18u + 6 ? p + at + 1 + names * 18u : (const uint8_t *)"\0\0\0\0\0\0";
            status_header(e, q->status, unit, names);
            memset(q->status + 20, 0, 8); /* remote counters unknown */
            for (unsigned j = 0; j < keep; j++) {
                const uint8_t *s = p + at + 1 + j * 18; uint8_t *b = q->status + NB_ADAPTER_STATUS + j * NB_NAME_BUFFER;
                memcpy(b, s, NB_NAME); b[16] = 0; unsigned f = s[16];
                b[17] = (uint8_t)((f & 0x80 ? 0x80 : 0) | (f & 0x10 ? 0x05 : f & 0x08 ? 0x06 : f & 0x04 ? 0x04 : 0x00));
            }
            q->status_bytes = NB_ADAPTER_STATUS + keep * NB_NAME_BUFFER; q->found = true; query_finish(e, q); return;
        }
        /* fx-resolvqual: RFC 1002 4.2.14 NEGATIVE NAME QUERY RESPONSE
         * carries its RR as type NULL (0x000A), TTL 0, no data (Samba nmbd
         * sends exactly that); a positive answer is type NB (0x0020). */
        if (!same(q->name, name) || (type != 0x20 && !(rcode && type == 0x0a))) return;
        bool from_wins = q->phase == 0 && from == e->config.wins[q->server];
        if (q->phase == 0 && !from_wins) return;
        if (rcode) {
            /* WINS negative answer (NAM_ERR): an h-node continues with
             * broadcast; for p- and m-nodes WINS was the last phase. */
            if (from_wins && !query_next(e, q)) query_finish(e, q);
            return;
        }
        for (unsigned j = 0; j + 6 <= rd && q->count < 8; j += 6) {
            uint32_t a; memcpy(&a, p + at + j + 2, 4);
            if (!j) q->group = (be16(p + at) & 0x8000u) != 0;
            bool seen = false;
            for (unsigned x = 0; x < q->count; x++) if (q->addresses[x] == a) seen = true;
            if (!seen) q->addresses[q->count++] = a;
        }
        if (!q->count) return;
        q->found = true;
        /* A broadcast group query collects answers until its timeout. */
        if (!(q->phase == 1 && q->group)) query_finish(e, q);
        return;
    }
}
static void name_input(struct nb_engine *e, uint32_t from, uint16_t port, const uint8_t *p, unsigned bytes)
{
    if (bytes < 12) return;
    unsigned flags = be16(p + 2), opcode = flags >> 11 & 15;
    if (flags & 0x8000) { name_response(e, p, bytes, from, flags); return; }
    if (be16(p + 4) != 1) return;
    uint8_t name[NB_NAME]; unsigned k = nb_decode_name(p + 12, bytes - 12, name, e->config.scope);
    if (!k || 12 + k + 4 > bytes || be16(p + 12 + k + 2) != 1) return;
    unsigned qend = 12 + k + 4, type = be16(p + 12 + k);
    if (from == e->config.address && opcode != 0) return;
    if (opcode == 0 && (type == 0x20 || type == 0x21)) respond_query(e, p, qend, from, port, name, type, (flags & 0x10) != 0);
    else if ((opcode == 5 || opcode == 8 || opcode == 9) && type == 0x20) defend(e, p, bytes, qend, from, port, name);
    else if (opcode == 6) cache_drop(e, name);
}
static void datagram_input(struct nb_engine *e, uint32_t from, const uint8_t *p, unsigned bytes)
{
    if (bytes < 14 || p[0] < 0x10 || p[0] > 0x12 || (p[1] & 3) != 2) return; /* unfragmented only */
    uint32_t source_ip; memcpy(&source_ip, p + 4, 4);
    if (source_ip == e->config.address || from == e->config.address) return; /* our own broadcast */
    unsigned length = be16(p + 10);
    if (length + 14u > bytes) return;
    bytes = length + 14u;
    uint8_t source[NB_NAME], dest[NB_NAME];
    unsigned at = 14, k = nb_decode_name(p + at, bytes - at, source, e->config.scope);
    if (!k) return;
    at += k; k = nb_decode_name(p + at, bytes - at, dest, e->config.scope);
    if (!k) return;
    at += k;
    if (bytes - at > NB_MAX_DATAGRAM) return;
    e->recv++;
    deliver_datagram(e, p[0] == 0x12, source, dest, p + at, bytes - at);
}
void nb_udp_input(struct nb_engine *e, uint32_t from, uint16_t from_port, uint16_t port, const uint8_t *p, unsigned bytes)
{
    if (port == NB_NAME_PORT) name_input(e, from, from_port, p, bytes);
    else if (port == NB_DATAGRAM_PORT) datagram_input(e, from, p, bytes);
}

/* ---- session transport --------------------------------------------------- */
static unsigned session_request(struct nb_engine *e, uint8_t *out, unsigned cap, const uint8_t called[NB_NAME], const uint8_t calling[NB_NAME])
{
    unsigned at = 4, k = nb_encode_name(out + at, cap - at, called, e->config.scope);
    if (!k) return 0;
    at += k; k = nb_encode_name(out + at, cap - at, calling, e->config.scope);
    if (!k) return 0;
    at += k; out[0] = 0x81; out[1] = 0; wb16(out + 2, at - 4);
    return at;
}
void nb_tcp_connected(struct nb_engine *e, uint32_t conn, int error)
{
    struct nb_session *s = session_conn(e, conn);
    if (!s || s->state != NB_S_CALLING || !s->call) return;
    if (error) { struct nb_request *r = s->call; s->call = 0; s->has_conn = false; e->ops.tcp_close(e->ops.ctx, conn, true); memset(s, 0, sizeof(*s)); finish(e, r, NB_NOCALL); return; }
    uint8_t p[4 + 2 * 98]; struct nb_request *r = s->call;
    unsigned n = session_request(e, p, sizeof(p), r->callname, s->name->name);
    if (!n || e->ops.tcp_send(e->ops.ctx, conn, p, n) != (int)n) {
        s->call = 0; e->ops.tcp_close(e->ops.ctx, conn, true); memset(s, 0, sizeof(*s)); finish(e, r, NB_NOCALL);
    }
}
static void call_reply(struct nb_engine *e, struct nb_session *s)
{
    struct nb_request *r = s->call; unsigned type = s->header[0];
    if (type == 0x82) {
        s->call = 0; s->state = NB_S_ESTABLISHED; memcpy(s->remote, r->callname, NB_NAME);
        r->out_lsn = s->lsn; r->out_num = s->name->num; finish(e, r, NB_GOODRET); return;
    }
    e->ops.tcp_close(e->ops.ctx, s->conn, true); s->has_conn = false;
    if (type == 0x84 && r->retargets < 3) { /* RFC 1002 4.3.5 */
        uint32_t ip; memcpy(&ip, s->control, 4); unsigned port = be16(s->control + 4);
        r->retargets++; s->header_got = s->control_got = 0; call_connect(e, s, ip, (uint16_t)port); return;
    }
    uint8_t why = s->control[0];
    s->call = 0; memset(s, 0, sizeof(*s));
    finish(e, r, type == 0x83 && why == 0x83 ? NB_REMTFUL : NB_NOCALL);
}
static void reject(struct nb_engine *e, uint32_t conn, unsigned why)
{
    uint8_t p[5] = {0x83, 0, 0, 1, (uint8_t)why};
    (void)e->ops.tcp_send(e->ops.ctx, conn, p, 5);
    e->ops.tcp_close(e->ops.ctx, conn, false);
}
static void incoming_request(struct nb_engine *e, struct nb_incoming *in)
{
    uint8_t called[NB_NAME], calling[NB_NAME]; unsigned length = be16(in->packet + 2);
    unsigned k = nb_decode_name(in->packet + 4, length, called, e->config.scope);
    unsigned k2 = k ? nb_decode_name(in->packet + 4 + k, length - k, calling, e->config.scope) : 0;
    uint32_t conn = in->conn; in->used = false;
    if (!k2) { reject(e, conn, 0x8f); return; }
    struct nb_name *n = local_holder(e, called);
    if (!n || n->group) { reject(e, conn, 0x82); return; }
    unsigned why = 0x80; struct nb_request *l = listen_for(e, called, calling, &why);
    if (!l) { reject(e, conn, why); return; }
    struct nb_session *s = accept_listen(e, l, calling);
    if (!s) { park(e, l, K_LISTEN, 0); reject(e, conn, 0x83); return; }
    s->has_conn = true; s->conn = conn; s->remote_ip = in->ip; s->local = false;
    static const uint8_t ok[4] = {0x82, 0, 0, 0};
    if (e->ops.tcp_send(e->ops.ctx, conn, ok, 4) != 4) { s->has_conn = false; e->ops.tcp_close(e->ops.ctx, conn, true); memset(s, 0, sizeof(*s)); park(e, l, K_LISTEN, 0); return; }
    finish(e, l, NB_GOODRET);
}
void nb_tcp_accepted(struct nb_engine *e, uint32_t conn, uint32_t ip)
{
    for (unsigned i = 0; i < NB_INCOMING; i++) {
        struct nb_incoming *in = &e->incoming[i];
        if (in->used) continue;
        memset(in, 0, sizeof(*in)); in->used = true; in->conn = conn; in->ip = ip; in->due = now(e) + INCOMING_MS;
        return;
    }
    e->ops.tcp_close(e->ops.ctx, conn, true);
}
unsigned nb_tcp_input(struct nb_engine *e, uint32_t conn, const uint8_t *p, unsigned n)
{
    for (unsigned i = 0; i < NB_INCOMING; i++) {
        struct nb_incoming *in = &e->incoming[i];
        if (!in->used || in->conn != conn) continue;
        unsigned used = 0;
        while (used < n && in->used) {
            unsigned want = in->got < 4 ? 4 : 4 + be16(in->packet + 2) + ((in->packet[1] & 1) ? 65536u : 0);
            if (in->got == 4 && (in->packet[0] != 0x81 || want > sizeof(in->packet))) {
                if (in->packet[0] == 0x85 && want == 4) { in->got = 0; continue; }
                in->used = false; reject(e, conn, 0x8f); return n;
            }
            unsigned k = want - in->got; if (k > n - used) k = n - used;
            memcpy(in->packet + in->got, p + used, k); in->got += k; used += k;
            if (in->got == want && want > 4) { incoming_request(e, in); break; }
        }
        return n;
    }
    struct nb_session *s = session_conn(e, conn);
    if (!s) return n;
    unsigned used = 0; e->recv++; s->keepalive = now(e) + KEEPALIVE_MS;
    while (used < n && s->state != NB_S_FREE && s->has_conn) {
        if (s->header_got < 4) {
            if (!s->header_got && !s->partial && s->rx_head && s->rx_bytes >= NB_WINDOW) { s->input_blocked = true; return used; }
            unsigned k = 4 - s->header_got; if (k > n - used) k = n - used;
            memcpy(s->header + s->header_got, p + used, k); s->header_got += k; used += k;
            if (s->header_got < 4) break;
            uint32_t length = (uint32_t)(s->header[1] & 1) << 16 | be16(s->header + 2);
            if (s->state == NB_S_CALLING) {
                if ((s->header[0] == 0x82 && length) || (s->header[0] == 0x83 && length != 1) ||
                    (s->header[0] == 0x84 && length != 6) || (s->header[0] < 0x82 || s->header[0] > 0x84) || (s->header[1] & 0xfe)) {
                    struct nb_request *r = s->call; s->call = 0; e->ops.tcp_close(e->ops.ctx, conn, true); memset(s, 0, sizeof(*s)); finish(e, r, NB_NOCALL); return n;
                }
                if (!length) { call_reply(e, s); if (s->state != NB_S_ESTABLISHED) return n; s->header_got = 0; continue; }
                continue;
            }
            if (s->header[0] == 0x85 && !length) { s->header_got = 0; continue; }
            if (s->header[0] != 0x00 || (s->header[1] & 0xfe)) { session_lost(e, s, true); return n; }
            s->partial = zalloc(e, sizeof(*s->partial) + length);
            if (!s->partial) { session_lost(e, s, true); return n; }
            s->partial->length = length; s->partial_got = 0;
            if (!length) { queue_message(s, s->partial); s->partial = 0; s->header_got = 0; deliver(e, s); }
            continue;
        }
        if (s->state == NB_S_CALLING) {
            uint32_t length = be16(s->header + 2);
            unsigned k = length - s->control_got; if (k > n - used) k = n - used;
            memcpy(s->control + s->control_got, p + used, k); s->control_got += k; used += k;
            if (s->control_got == length) { call_reply(e, s); if (s->state != NB_S_ESTABLISHED) return n; s->header_got = 0; }
            continue;
        }
        struct nb_msg *m = s->partial;
        unsigned k = m->length - s->partial_got; if (k > n - used) k = n - used;
        memcpy(m->data + s->partial_got, p + used, k); s->partial_got += k; used += k;
        if (s->partial_got == m->length) { s->partial = 0; s->header_got = 0; queue_message(s, m); deliver(e, s); }
    }
    return used < n && s->state == NB_S_FREE ? n : used;
}
void nb_tcp_closed(struct nb_engine *e, uint32_t conn, bool reset)
{
    for (unsigned i = 0; i < NB_INCOMING; i++) if (e->incoming[i].used && e->incoming[i].conn == conn) e->incoming[i].used = false;
    struct nb_session *s = session_conn(e, conn);
    if (!s) return;
    s->has_conn = false;
    if (s->state == NB_S_CALLING) { struct nb_request *r = s->call; s->call = 0; memset(s, 0, sizeof(*s)); if (r) finish(e, r, NB_NOCALL); return; }
    if (s->partial) { release(e, s->partial, sizeof(*s->partial) + s->partial->length); s->partial = 0; reset = true; }
    session_lost(e, s, reset);
}
void nb_tcp_writable(struct nb_engine *e, uint32_t conn)
{
    struct nb_session *s = session_conn(e, conn);
    if (s && s->state == NB_S_ESTABLISHED) pump(e, s);
}

/* ---- commands ------------------------------------------------------------ */
static bool cancelable(unsigned command)
{
    switch (command) {
    case NB_CALL: case NB_LISTEN: case NB_SEND: case NB_SENDNA: case NB_CHAINSEND: case NB_CHAINSENDNA:
    case NB_RECV: case NB_RECVANY: case NB_DGRECV: case NB_DGRECVBC: case NB_ASTAT: case NB_FINDNAME:
    case NB_HANGUP: case NB_RESOLVE: return true;
    default: return false;
    }
}
static uint8_t cancel(struct nb_engine *e, struct nb_request *c)
{
    for (struct nb_request *r = e->parked; r; r = r->next) {
        if (r->client != c->client || r->tag != c->cancel) continue;
        if (!cancelable(r->command)) return NB_CANCEL_BAD;
        if (r->command == NB_CALL) {
            for (unsigned i = 0; i < NB_SESSIONS; i++) if (e->sessions[i].call == r) { e->sessions[i].call = 0; memset(&e->sessions[i], 0, sizeof(e->sessions[i])); }
        }
        retire(e, r, NB_CMDCAN); return NB_GOODRET;
    }
    for (unsigned i = 0; i < NB_NAMES; i++)
        if (e->names[i].add && e->names[i].client == c->client && e->names[i].add->tag == c->cancel) return NB_CANCEL_BAD;
    for (unsigned i = 0; i < NB_SESSIONS; i++) {
        struct nb_session *s = &e->sessions[i];
        if (s->state == NB_S_FREE || s->client != c->client) continue;
        if (s->call && s->call->tag == c->cancel) {
            struct nb_request *r = s->call; s->call = 0;
            if (s->has_conn) e->ops.tcp_close(e->ops.ctx, s->conn, true);
            memset(s, 0, sizeof(*s)); finish(e, r, NB_CMDCAN); return NB_GOODRET;
        }
        bool hit = s->hangup && s->hangup->tag == c->cancel;
        for (struct nb_request *r = s->sends; r && !hit; r = r->next) hit = r->tag == c->cancel;
        if (!hit) continue;
        /* IBM NetBIOS: cancelling a send or hangup ends the session. */
        for (struct nb_request **at = &s->sends; *at; at = &(*at)->next)
            if ((*at)->tag == c->cancel) { struct nb_request *r = *at; *at = r->next; finish(e, r, NB_CMDCAN); break; }
        if (s->hangup && s->hangup->tag == c->cancel) { struct nb_request *h = s->hangup; s->hangup = 0; finish(e, h, NB_CMDCAN); }
        session_lost(e, s, true);
        return NB_GOODRET;
    }
    return NB_CANOCCR;
}
static void reset_client(struct nb_engine *e, struct nb_client *c, struct nb_request *except)
{
    for (struct nb_request *r = e->parked, *next; r; r = next) {
        next = r->next;
        if (r->client == c && r != except) {
            if (r->command == NB_CALL)
                for (unsigned i = 0; i < NB_SESSIONS; i++) if (e->sessions[i].call == r) { e->sessions[i].call = 0; memset(&e->sessions[i], 0, sizeof(e->sessions[i])); }
            retire(e, r, NB_CMDCAN);
        }
    }
    for (unsigned i = 0; i < NB_SESSIONS; i++) {
        struct nb_session *s = &e->sessions[i];
        if (s->state == NB_S_FREE || s->client != c) continue;
        if (s->call) { struct nb_request *r = s->call; s->call = 0; if (s->has_conn) e->ops.tcp_close(e->ops.ctx, s->conn, true); memset(s, 0, sizeof(*s)); finish(e, r, NB_CMDCAN); continue; }
        while (s->sends) { struct nb_request *r = s->sends; s->sends = r->next; finish(e, r, NB_CMDCAN); }
        if (s->hangup) { struct nb_request *h = s->hangup; s->hangup = 0; finish(e, h, NB_CMDCAN); }
        if (s->peer) { struct nb_session *p = s->peer; s->peer = 0; p->peer = 0; session_lost(e, p, true); }
        if (s->state == NB_S_ESTABLISHED) s->state = NB_S_ABORTED;
        session_free(e, s);
    }
    for (unsigned i = 0; i < NB_NAMES; i++) {
        struct nb_name *n = &e->names[i];
        if (n->state == NB_N_FREE || n->client != c) continue;
        struct nb_request *r = n->add; n->add = 0;
        if (n->state == NB_N_DEREGISTERED) n->state = NB_N_REGISTERED;
        name_release(e, n); memset(n, 0, sizeof(*n));
        if (r) finish(e, r, NB_CMDCAN);
    }
}
static void do_reset(struct nb_engine *e, struct nb_request *r)
{
    struct nb_client *c = r->client;
    reset_client(e, c, r);
    unsigned sessions = r->lsn ? NB_DEFAULT_SESSIONS : r->callname[0] ? r->callname[0] : NB_DEFAULT_SESSIONS;
    unsigned names = r->lsn ? NB_DEFAULT_NAMES : r->callname[2] ? r->callname[2] : NB_DEFAULT_NAMES;
    c->max_sessions = (uint8_t)(sessions > 254 ? 254 : sessions);
    c->max_names = (uint8_t)(names > 254 ? 254 : names);
    c->name_number_1 = !r->lsn && r->callname[3];
    c->next_num = 2; c->next_lsn = 1;
    finish(e, r, NB_GOODRET);
}
static void session_status(struct nb_engine *e, struct nb_request *r)
{
    struct nb_client *c = r->client; struct nb_name *n = 0;
    if (!wildcard(r->name)) { n = client_name(e, c, r->name); if (!n) { finish(e, r, NB_NOWILD); return; } }
    if (r->length < NB_SESSION_HEADER) { finish(e, r, NB_BUFLEN); return; }
    uint8_t *h = r->buffer; memset(h, 0, NB_SESSION_HEADER);
    h[0] = n ? n->num : 0;
    unsigned room = (r->length - NB_SESSION_HEADER) / NB_SESSION_BUFFER, total = 0, written = 0;
    for (struct nb_request *q = e->parked; q; q = q->next) {
        if (q->client != c) continue;
        if (q->kind == K_DGRECV && (!n || q->num == n->num || q->num == 0xff)) h[2]++;
        if (q->kind == K_RECVANY && (!n || q->num == n->num || q->num == 0xff)) h[3]++;
        if (q->kind == K_LISTEN && (!n || same(q->name, n->name))) {
            total++;
            if (written < room) {
                uint8_t *b = h + NB_SESSION_HEADER + written++ * NB_SESSION_BUFFER; memset(b, 0, NB_SESSION_BUFFER);
                b[1] = 1; memcpy(b + 2, q->name, NB_NAME); memcpy(b + 18, q->callname, NB_NAME);
            }
        }
    }
    for (unsigned i = 0; i < NB_SESSIONS; i++) {
        struct nb_session *s = &e->sessions[i];
        if (s->state == NB_S_FREE || s->client != c || (n && s->name != n)) continue;
        total++;
        if (written >= room) continue;
        uint8_t *b = h + NB_SESSION_HEADER + written++ * NB_SESSION_BUFFER; memset(b, 0, NB_SESSION_BUFFER);
        b[0] = s->lsn;
        b[1] = s->state == NB_S_CALLING ? 2 : s->state == NB_S_ESTABLISHED ? (s->hangup ? 4 : 3) : s->state == NB_S_CLOSED ? 5 : 6;
        if (s->name) memcpy(b + 2, s->name->name, NB_NAME);
        memcpy(b + 18, s->state == NB_S_CALLING && s->call ? s->call->callname : s->remote, NB_NAME);
        for (struct nb_request *q = e->parked; q; q = q->next) if (q->kind == K_RECV && q->client == c && q->lsn == s->lsn) b[34]++;
        for (struct nb_request *q = s->sends; q; q = q->next) b[35]++;
    }
    h[1] = (uint8_t)(total > 255 ? 255 : total);
    r->out_length = NB_SESSION_HEADER + written * NB_SESSION_BUFFER;
    finish(e, r, written < total ? NB_INCOMP : NB_GOODRET);
}
static void do_call(struct nb_engine *e, struct nb_request *r)
{
    struct nb_client *c = r->client; struct nb_name *n = client_name(e, c, r->name);
    if (!usable(n)) { finish(e, r, NB_NOWILD); return; }
    if (wildcard(r->callname) || !r->callname[0]) { finish(e, r, NB_NOWILD); return; }
    struct nb_session *s = session_new(e, c, n);
    if (!s) { finish(e, r, NB_LOCTFUL); return; }
    s->rto = r->rto; s->sto = r->sto; s->call = r; memcpy(s->remote, r->callname, NB_NAME);
    struct nb_name *target = local_holder(e, r->callname);
    if (target) {
        /* Local session (Windows 98 VNETBIOS loops sessions between local names). */
        unsigned why = 0; struct nb_request *l = target->group ? 0 : listen_for(e, r->callname, n->name, &why);
        struct nb_session *p = l ? accept_listen(e, l, n->name) : 0;
        if (!p) { if (l) park(e, l, K_LISTEN, 0); s->call = 0; memset(s, 0, sizeof(*s)); finish(e, r, NB_NOCALL); return; }
        s->state = NB_S_ESTABLISHED; s->local = p->local = true; s->peer = p; p->peer = s; s->call = 0;
        r->out_lsn = s->lsn; r->out_num = n->num;
        finish(e, l, NB_GOODRET); finish(e, r, NB_GOODRET);
        return;
    }
    r->due = now(e) + CALL_MS;
    resolve(e, r, r->callname, false, 0);
}
static bool admit_send(struct nb_engine *e, struct nb_request *r, struct nb_session **out)
{
    struct nb_session *s = session_lsn(e, r->client, r->lsn);
    if (!s || s->state == NB_S_CALLING) { finish(e, r, NB_SNUMOUT); return false; }
    if (s->state != NB_S_ESTABLISHED || s->hangup) {
        if (s->hangup) { finish(e, r, NB_SNUMOUT); return false; }
        uint8_t code = session_report(s); s->reported = true; finish(e, r, code);
        if (!s->rx_head) session_free(e, s);
        return false;
    }
    *out = s; return true;
}
static void do_send(struct nb_engine *e, struct nb_request *r)
{
    struct nb_session *s;
    unsigned limit = r->command == NB_CHAINSEND || r->command == NB_CHAINSENDNA ? 131070u : 65535u;
    if (r->length > limit) { finish(e, r, NB_BUFLEN); return; }
    if (!admit_send(e, r, &s)) return;
    r->sent = 0; r->due = 0; r->next = 0; r->kind = K_NONE;
    struct nb_request **at = &s->sends; while (*at) at = &(*at)->next; *at = r;
    pump(e, s);
}
static void do_recv(struct nb_engine *e, struct nb_request *r)
{
    struct nb_session *s = session_lsn(e, r->client, r->lsn);
    if (!s || s->state == NB_S_CALLING) { finish(e, r, NB_SNUMOUT); return; }
    park(e, r, K_RECV, s->rto ? now(e) + (uint64_t)s->rto * 500u : 0);
    deliver(e, s);
}
static void do_recvany(struct nb_engine *e, struct nb_request *r)
{
    if (r->num != 0xff && !client_number(e, r->client, r->num)) { finish(e, r, NB_ILLNN); return; }
    park(e, r, K_RECVANY, 0);
    for (unsigned i = 0; i < NB_SESSIONS && r->kind == K_RECVANY; i++) {
        struct nb_session *s = &e->sessions[i];
        if (s->state != NB_S_FREE && s->state != NB_S_CALLING && s->client == r->client && (s->rx_head || s->state != NB_S_ESTABLISHED)) deliver(e, s);
    }
}
static void do_hangup(struct nb_engine *e, struct nb_request *r)
{
    struct nb_session *s = session_lsn(e, r->client, r->lsn);
    if (!s || s->state == NB_S_CALLING) { finish(e, r, NB_SNUMOUT); return; }
    if (s->state != NB_S_ESTABLISHED) {
        uint8_t code = session_report(s); r->out_lsn = s->lsn;
        for (struct nb_request *q = e->parked, *next; q; q = next) { next = q->next; if (q->kind == K_RECV && q->client == s->client && q->lsn == s->lsn) retire(e, q, code); }
        session_free(e, s); finish(e, r, code); return;
    }
    if (s->hangup) { finish(e, r, NB_SNUMOUT); return; }
    for (struct nb_request *q = e->parked, *next; q; q = next) {
        next = q->next;
        if (q->kind == K_RECV && q->client == s->client && q->lsn == s->lsn) { q->out_lsn = s->lsn; retire(e, q, NB_SCLOSED); }
    }
    s->hangup = r; r->due = now(e) + HANGUP_MS;
    pump(e, s);
}
static void do_dgsend(struct nb_engine *e, struct nb_request *r, bool broadcast)
{
    if (r->length > NB_MAX_DATAGRAM) { finish(e, r, NB_BUFLEN); return; }
    uint8_t source[NB_NAME];
    if (!datagram_source(e, r, source)) { finish(e, r, NB_ILLNN); return; }
    if (broadcast) {
        static const uint8_t star[NB_NAME] = {'*'};
        deliver_datagram(e, true, source, star, r->buffer, r->length);
        datagram_send(e, 0x12, source, star, r->buffer, r->length, e->config.broadcast);
        finish(e, r, NB_GOODRET); return;
    }
    if (wildcard(r->callname)) { finish(e, r, NB_NOWILD); return; }
    struct nb_name *local = local_holder(e, r->callname);
    deliver_datagram(e, false, source, r->callname, r->buffer, r->length);
    if (local && !local->group) { finish(e, r, NB_GOODRET); return; }
    resolve(e, r, r->callname, false, 0);
}
static void do_delname(struct nb_engine *e, struct nb_request *r)
{
    struct nb_name *n = client_name(e, r->client, r->name);
    if (!n || n->state == NB_N_DEREGISTERED) { finish(e, r, NB_NOWILD); return; }
    if (n->state == NB_N_REGISTERING) {
        struct nb_request *a = n->add; n->add = 0; memset(n, 0, sizeof(*n));
        if (a) finish(e, a, NB_NAMERR);
        finish(e, r, NB_GOODRET); return;
    }
    if (name_busy(e, n)) {
        uint8_t num = n->num; struct nb_client *c = n->client;
        n->state = NB_N_DEREGISTERED;
        for (struct nb_request *q = e->parked, *next; q; q = next) {
            next = q->next;
            if (q->client == c && ((q->kind == K_LISTEN && same(q->name, r->name)) || ((q->kind == K_DGRECV || q->kind == K_DGRECVBC) && q->num == num)))
                retire(e, q, NB_NAMERR);
        }
        finish(e, r, NB_ACTSES); return;
    }
    name_free(e, n); finish(e, r, NB_GOODRET);
}
bool nb_submit(struct nb_engine *e, struct nb_request *r)
{
    bool done_now = false;
    r->retcode = NB_PENDING; r->out_length = 0; r->out_lsn = r->lsn; r->out_num = r->num;
    memcpy(r->out_callname, r->callname, NB_NAME);
    r->kind = K_NONE; r->step = 0; r->retargets = 0; r->object = 0; r->sent = 0; r->next = r->prev = 0; r->due = 0;
    unsigned command = r->command & 0x7f; r->command = (uint8_t)command;
    /* fx-kfix-r7 (review P1-1): an unprivileged request (a DOS VM's NCB) may
     * not purge the machine-wide name cache or use the resolver service;
     * like any command code IBM NetBIOS does not define, it is NB_ILLCMD. */
    if ((command == NB_RESOLVE || command == NB_PRELOAD) && !r->privileged) { finish(e, r, NB_ILLCMD); return true; }
    if (command == NB_ENUM) {
        if (r->length < NB_LANA_ENUM) { finish(e, r, NB_BUFLEN); return true; }
        memset(r->buffer, 0, NB_LANA_ENUM); r->buffer[0] = 1; r->buffer[1] = 0; r->out_length = NB_LANA_ENUM;
        finish(e, r, NB_GOODRET); return true;
    }
    if (r->lana != 0) { finish(e, r, NB_BRIDGE); return true; }
    if (!r->client || !r->client->used) { finish(e, r, NB_ENVNOTDEF); return true; }
    switch (command) {
    case NB_RESET: do_reset(e, r); break;
    case NB_ADDNAME: add_name(e, r, false); break;
    case NB_ADDGRNAME: add_name(e, r, true); break;
    case NB_DELNAME: do_delname(e, r); break;
    case NB_CALL: do_call(e, r); break;
    case NB_LISTEN: {
        struct nb_name *n = client_name(e, r->client, r->name);
        if (!usable(n)) { finish(e, r, NB_NOWILD); break; }
        if (!r->callname[0]) { finish(e, r, NB_NOWILD); break; }
        park(e, r, K_LISTEN, 0); break;
    }
    case NB_SEND: case NB_SENDNA: case NB_CHAINSEND: case NB_CHAINSENDNA: do_send(e, r); break;
    case NB_RECV: do_recv(e, r); break;
    case NB_RECVANY: do_recvany(e, r); break;
    case NB_HANGUP: do_hangup(e, r); break;
    case NB_DGSEND: do_dgsend(e, r, false); break;
    case NB_DGSENDBC: do_dgsend(e, r, true); break;
    case NB_DGRECV:
        if (r->num != 0xff && r->num != 1 && !usable(client_number(e, r->client, r->num))) { finish(e, r, NB_ILLNN); break; }
        park(e, r, K_DGRECV, 0); break;
    case NB_DGRECVBC:
        if (r->num != 0xff && r->num != 1 && !usable(client_number(e, r->client, r->num))) { finish(e, r, NB_ILLNN); break; }
        park(e, r, K_DGRECVBC, 0); break;
    case NB_ASTAT:
        if (r->length < NB_ADAPTER_STATUS) { finish(e, r, NB_BUFLEN); break; }
        if (wildcard(r->callname) || local_holder(e, r->callname)) { local_status(e, r); break; }
        resolve(e, r, r->callname, false, 0); break;
    case NB_SSTAT: session_status(e, r); break;
    case NB_FINDNAME:
        if (r->length < NB_FIND_HEADER) { finish(e, r, NB_BUFLEN); break; }
        if (wildcard(r->callname)) { finish(e, r, NB_NOWILD); break; }
        resolve(e, r, r->callname, false, 0); break;
    case NB_RESOLVE:
        if (r->length < 4) { finish(e, r, NB_BUFLEN); break; }
        resolve(e, r, r->callname, false, 0); break;
    case NB_PRELOAD: do_preload(e, r); break;
    case NB_CANCEL: finish(e, r, cancel(e, r)); break;
    case NB_UNLINK: finish(e, r, NB_GOODRET); break;
    default: finish(e, r, NB_ILLCMD); break;
    }
    done_now = r->retcode != NB_PENDING;
    return done_now;
}

/* ---- timers -------------------------------------------------------------- */
void nb_tick(struct nb_engine *e)
{
    uint64_t t = now(e);
    for (unsigned i = 0; i < NB_NAMES; i++) {
        struct nb_name *n = &e->names[i];
        if (n->state == NB_N_REGISTERING && n->due && t >= n->due) name_timeout(e, n);
        else if (n->state == NB_N_REGISTERED && n->refresh && t >= n->refresh) name_timeout(e, n);
    }
    for (unsigned i = 0; i < NB_QUERIES; i++) {
        struct nb_query *q = &e->queries[i];
        if (!q->used || q->done || t < q->due) continue;
        if (q->found) query_finish(e, q); /* broadcast group answers collected */
        else query_timeout(e, q);
    }
    for (struct nb_request *r = e->parked, *next; r; r = next) {
        next = r->next;
        if (r->kind == K_RECV && r->due && t >= r->due) retire(e, r, NB_CMDTMO);
    }
    for (unsigned i = 0; i < NB_INCOMING; i++) {
        struct nb_incoming *in = &e->incoming[i];
        if (in->used && t >= in->due) { in->used = false; e->ops.tcp_close(e->ops.ctx, in->conn, true); }
    }
    for (unsigned i = 0; i < NB_SESSIONS; i++) {
        struct nb_session *s = &e->sessions[i];
        if (s->state == NB_S_CALLING && s->call && s->call->due && t >= s->call->due && s->has_conn) {
            struct nb_request *r = s->call; s->call = 0; e->ops.tcp_close(e->ops.ctx, s->conn, true); memset(s, 0, sizeof(*s)); finish(e, r, NB_CMDTMO); continue;
        }
        if (s->state != NB_S_ESTABLISHED) continue;
        if (s->sends && s->sends->due && t >= s->sends->due) {
            /* IBM NetBIOS: a send time-out ends the session. */
            struct nb_request *r = s->sends; s->sends = r->next; finish(e, r, NB_CMDTMO);
            session_lost(e, s, true); continue;
        }
        if (s->hangup && t >= s->hangup->due) {
            struct nb_request *h = s->hangup; s->hangup = 0;
            while (s->sends) { struct nb_request *r = s->sends; s->sends = r->next; finish(e, r, NB_SCLOSED); }
            struct nb_session *p = s->peer;
            if (p) { s->peer = 0; p->peer = 0; session_lost(e, p, true); }
            s->state = NB_S_ABORTED; h->out_lsn = s->lsn; session_free(e, s); finish(e, h, NB_GOODRET); continue;
        }
        if (s->has_conn && !s->sends && t >= s->keepalive) {
            static const uint8_t keep[4] = {0x85, 0, 0, 0};
            (void)e->ops.tcp_send(e->ops.ctx, s->conn, keep, 4); s->keepalive = t + KEEPALIVE_MS;
        }
    }
}

void nb_init(struct nb_engine *e, const struct nb_ops *ops)
{
    memset(e, 0, sizeof(*e)); e->ops = *ops; e->trn = 0x4e42; e->datagram_id = 0x4e42;
}
void nb_configure(struct nb_engine *e, const struct nb_config *c)
{
    bool moved = c->address != e->config.address;
    e->config = *c;
    if (e->config.wins_count > NB_WINS) e->config.wins_count = NB_WINS;
    /* Names added while no adapter was up answer queries from now on. */
    if (c->up) for (unsigned i = 0; i < NB_NAMES; i++) if (e->names[i].state == NB_N_REGISTERED) e->names[i].network = true;
    if (!moved) return;
    /* A new address is registered again with WINS at once (refresh). */
    for (unsigned i = 0; i < NB_NAMES; i++)
        if (e->names[i].state == NB_N_REGISTERED && e->names[i].registered_with) e->names[i].refresh = 1;
}
struct nb_client *nb_client_open(struct nb_engine *e)
{
    for (unsigned i = 0; i < NB_CLIENTS; i++) {
        struct nb_client *c = &e->clients[i];
        if (c->used) continue;
        memset(c, 0, sizeof(*c)); c->used = true; c->id = ++e->next_client;
        c->max_sessions = NB_DEFAULT_SESSIONS; c->max_names = NB_DEFAULT_NAMES; c->next_num = 2; c->next_lsn = 1;
        return c;
    }
    return 0;
}
void nb_client_close(struct nb_engine *e, struct nb_client *c)
{
    if (!c || !c->used) return;
    reset_client(e, c, 0);
    memset(c, 0, sizeof(*c));
}
