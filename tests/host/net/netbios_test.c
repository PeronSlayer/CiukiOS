/* NetBIOS NCB engine over a simulated LAN: several NBT nodes, a WINS
 * server and a file-sharing server that retargets port 139 (RFC 1002 4.3.5).
 * SPDX-License-Identifier: MIT */
#include "../../../src/kernel/net/netbios.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static uint64_t clock_ms = 1000;
#define NODES 5
#define CONNS 64
struct node {
    struct nb_engine engine;
    uint32_t address;
    bool used, retarget_139, wins_server;
    unsigned udp_out;
};
static struct node nodes[NODES];
struct conn {
    bool used, closed, accepted_reported;
    int node, peer;
    uint32_t id;
    uint8_t *inbound;        /* bytes waiting for nb_tcp_input */
    unsigned inbound_bytes;
    bool resume;
    bool retargeter;         /* fake netshare on 139 */
    uint8_t request[256];
    unsigned request_got;
};
static struct conn conns[CONNS];
#define CONN_CAPACITY 40000u
static uint32_t next_conn = 100;
struct packet { int from; uint32_t to; uint16_t port, sport; unsigned bytes; uint8_t data[1500]; };
static struct packet *queue[4096];
static unsigned queued;
static unsigned lost_broadcasts; /* drop the next N broadcasts */

static uint32_t ip(const char *s) { return inet_addr(s); }
static uint32_t broadcast_ip;
static int node_of(void *ctx) { return (int)((struct node *)ctx - nodes); }
static uint64_t now_cb(void *ctx) { (void)ctx; return clock_ms; }
static void *alloc_cb(void *ctx, size_t n) { (void)ctx; return calloc(1, n); }
static void release_cb(void *ctx, void *p, size_t n) { (void)ctx; (void)n; free(p); }
static void udp_send(void *ctx, uint32_t to, uint16_t port, uint16_t sport, const void *p, unsigned n)
{
    struct packet *k = calloc(1, sizeof(*k));
    k->from = node_of(ctx); k->to = to; k->port = port; k->sport = sport; k->bytes = n; memcpy(k->data, p, n);
    nodes[k->from].udp_out++;
    queue[queued++] = k;
}
static struct conn *conn_by_id(uint32_t id)
{
    for (unsigned i = 0; i < CONNS; i++) if (conns[i].used && conns[i].id == id) return &conns[i];
    return 0;
}
static struct conn *conn_new(int node)
{
    for (unsigned i = 0; i < CONNS; i++) if (!conns[i].used) {
        memset(&conns[i], 0, sizeof(conns[i])); conns[i].used = true; conns[i].node = node; conns[i].id = next_conn++;
        conns[i].inbound = malloc(CONN_CAPACITY); return &conns[i];
    }
    abort();
}
static void conn_free(struct conn *c) { free(c->inbound); memset(c, 0, sizeof(*c)); }
struct event { int kind; int node; uint32_t conn; int error; uint32_t ip; };
static struct event events[1024];
static unsigned event_count;
static void post(int kind, int node, uint32_t conn, int error, uint32_t address)
{ events[event_count++] = (struct event){kind, node, conn, error, address}; }
static int tcp_connect(void *ctx, uint32_t to, uint16_t port, uint32_t *out)
{
    int from = node_of(ctx);
    struct conn *a = conn_new(from); *out = a->id;
    int target = -1;
    for (int i = 0; i < NODES; i++) if (nodes[i].used && nodes[i].address == to) target = i;
    bool listening = target >= 0 && (port == NB_RETARGET_PORT || port == NB_SESSION_PORT);
    if (!listening) { post(1, from, a->id, -111, 0); return 0; }
    struct conn *b = conn_new(target);
    a->peer = (int)(b - conns); b->peer = (int)(a - conns);
    b->retargeter = port == NB_SESSION_PORT && nodes[target].retarget_139;
    post(1, from, a->id, 0, 0);
    if (!b->retargeter) post(2, target, b->id, 0, nodes[from].address);
    return 0;
}
static void retargeter_input(struct conn *b)
{
    /* netshare: a session request for a name that is not the server's own is
     * retargeted to the engine's port on the same address. */
    struct conn *a = &conns[b->peer];
    if (b->request_got < 4) return;
    unsigned want = 4 + ((unsigned)b->request[2] << 8 | b->request[3]);
    if (b->request_got < want) return;
    uint8_t reply[10] = {0x84, 0, 0, 6};
    memcpy(reply + 4, &nodes[b->node].address, 4); reply[8] = NB_RETARGET_PORT >> 8; reply[9] = NB_RETARGET_PORT & 255;
    memcpy(a->inbound + a->inbound_bytes, reply, 10); a->inbound_bytes += 10;
    b->closed = true; post(3, a->node, a->id, 0, 0);
}
static int tcp_send(void *ctx, uint32_t id, const void *p, unsigned n)
{
    (void)ctx;
    struct conn *c = conn_by_id(id);
    if (!c || c->closed) return -32;
    struct conn *peer = &conns[c->peer];
    if (!peer->used || peer->closed) return -32;
    if (peer->retargeter) {
        unsigned k = n > sizeof(peer->request) - peer->request_got ? (unsigned)sizeof(peer->request) - peer->request_got : n;
        memcpy(peer->request + peer->request_got, p, k); peer->request_got += k; retargeter_input(peer); return (int)n;
    }
    unsigned room = CONN_CAPACITY - peer->inbound_bytes, k = n < room ? n : room;
    memcpy(peer->inbound + peer->inbound_bytes, p, k); peer->inbound_bytes += k;
    return (int)k;
}
static void tcp_close(void *ctx, uint32_t id, bool abort_flag)
{
    (void)ctx;
    struct conn *c = conn_by_id(id);
    if (!c) return;
    struct conn *peer = c->peer >= 0 && conns[c->peer].used && conns[c->peer].peer == (int)(c - conns) ? &conns[c->peer] : 0;
    if (peer && !peer->closed && !peer->retargeter) post(abort_flag ? 4 : 3, peer->node, peer->id, 0, 0);
    if (peer) peer->peer = -1;
    conn_free(c);
}
static void tcp_resume(void *ctx, uint32_t id) { (void)ctx; struct conn *c = conn_by_id(id); if (c) c->resume = true; }
static bool shared_port(void *ctx, unsigned port) { (void)ctx; (void)port; return false; }

/* ---- fake WINS server (RFC 1002 5.1.3): unique names, NAM_ERR otherwise --- */
struct wins_entry { uint8_t name[16]; uint32_t address; bool group; };
static struct wins_entry wins_db[32];
static unsigned wins_count, wins_requests, wins_last_ont;
/* fx-resolvqual: negative query answers in the RFC 1002 4.2.14 layout (an RR
 * of type NULL, TTL 0, RDLENGTH 0, as Samba nmbd sends them), or without an
 * answer RR. */
static bool wins_negative_without_rr;
static void wins_input(int server, const struct packet *k)
{
    const uint8_t *p = k->data; wins_requests++;
    unsigned flags = (unsigned)p[2] << 8 | p[3], opcode = flags >> 11 & 15;
    uint8_t name[16]; unsigned n = nb_decode_name(p + 12, k->bytes - 12, name, "");
    if (!n) return;
    uint8_t out[200]; memcpy(out, p, 12 + n + 4);
    out[4] = 0; out[5] = 0; out[6] = 0; out[7] = 1; out[10] = 0; out[11] = 0;
    unsigned at = 12 + n + 4 - 4; /* answer RR replaces the question type/class */
    at = 12 + n;
    if (opcode == 5 || opcode == 8) {
        uint32_t address; memcpy(&address, p + 12 + n + 4 + 2 + 10 + 2, 4);
        bool group = p[12 + n + 4 + 2 + 10] & 0x80;
        wins_last_ont = p[12 + n + 4 + 2 + 10] & 0x60;
        unsigned rcode = 0; bool found = false;
        for (unsigned i = 0; i < wins_count; i++) if (!memcmp(wins_db[i].name, name, 16)) {
            found = true; if (!group && wins_db[i].address != address) rcode = 6;
        }
        if (!found && wins_count < 32) { memcpy(wins_db[wins_count].name, name, 16); wins_db[wins_count].address = address; wins_db[wins_count++].group = group; }
        out[2] = (uint8_t)(0x80 | opcode << 3 | 0x04 | 0x01); out[3] = (uint8_t)(0x80 | rcode);
        out[at] = 0; out[at + 1] = 0x20; out[at + 2] = 0; out[at + 3] = 1; out[at + 4] = 0; out[at + 5] = 0; out[at + 6] = 0x0e; out[at + 7] = 0x10;
        out[at + 8] = 0; out[at + 9] = 6; out[at + 10] = group ? 0x80 : 0; out[at + 11] = 0; memcpy(out + at + 12, &address, 4);
        udp_send(&nodes[server], k->to == broadcast_ip ? 0 : nodes[k->from].address, k->sport, 137, out, at + 16);
        queue[queued - 1]->from = server;
        return;
    }
    if (opcode == 0) {
        for (unsigned i = 0; i < wins_count; i++) if (!memcmp(wins_db[i].name, name, 16)) {
            out[2] = 0x85; out[3] = 0x80;
            out[at] = 0; out[at + 1] = 0x20; out[at + 2] = 0; out[at + 3] = 1; memset(out + at + 4, 0, 4); out[at + 7] = 60;
            out[at + 8] = 0; out[at + 9] = 6; out[at + 10] = wins_db[i].group ? 0x80 : 0; out[at + 11] = 0; memcpy(out + at + 12, &wins_db[i].address, 4);
            udp_send(&nodes[server], nodes[k->from].address, k->sport, 137, out, at + 16); return;
        }
        out[2] = 0x85; out[3] = 0x83; /* NAM_ERR */
        if (wins_negative_without_rr) { out[6] = 0; out[7] = 0; udp_send(&nodes[server], nodes[k->from].address, k->sport, 137, out, 12); return; }
        out[at] = 0; out[at + 1] = 0x0a; out[at + 2] = 0; out[at + 3] = 1; memset(out + at + 4, 0, 6);
        udp_send(&nodes[server], nodes[k->from].address, k->sport, 137, out, at + 10);
    }
}

static void deliver_packets(void)
{
    while (queued) {
        struct packet *k = queue[0];
        memmove(queue, queue + 1, (--queued) * sizeof(queue[0]));
        bool broadcast = k->to == broadcast_ip;
        if (broadcast && lost_broadcasts) { lost_broadcasts--; free(k); continue; }
        for (int i = 0; i < NODES; i++) {
            if (!nodes[i].used || i == k->from || (!broadcast && nodes[i].address != k->to)) continue;
            if (nodes[i].wins_server) { if (!broadcast && k->port == 137) wins_input(i, k); continue; }
            nb_udp_input(&nodes[i].engine, nodes[k->from].address, k->sport, k->port, k->data, k->bytes);
        }
        free(k);
    }
}
static void deliver_events(void)
{
    for (int round = 0; round < 1000; round++) {
        deliver_packets();
        bool any = false;
        while (event_count) {
            struct event ev = events[0]; memmove(events, events + 1, (--event_count) * sizeof(events[0])); any = true;
            struct nb_engine *e = &nodes[ev.node].engine;
            if (ev.kind == 1) nb_tcp_connected(e, ev.conn, ev.error);
            else if (ev.kind == 2) nb_tcp_accepted(e, ev.conn, ev.ip);
            else if (ev.kind == 3 || ev.kind == 4) {
                struct conn *c = conn_by_id(ev.conn);
                if (!c) continue;
                /* Deliver data received before the close first. */
                if (c->inbound_bytes) { events[event_count++] = ev; goto data; }
                c->closed = true; nb_tcp_closed(e, ev.conn, ev.kind == 4); conn_free(c);
            }
            deliver_packets();
        }
data:
        for (unsigned i = 0; i < CONNS; i++) {
            struct conn *c = &conns[i];
            if (!c->used || !c->inbound_bytes || c->retargeter) continue;
            uint32_t id = c->id;
            unsigned used = nb_tcp_input(&nodes[c->node].engine, c->id, c->inbound, c->inbound_bytes);
            c = &conns[i];
            if (!c->used || c->id != id) { any = true; continue; }
            if (used) { memmove(c->inbound, c->inbound + used, c->inbound_bytes - used); c->inbound_bytes -= used; any = true;
                struct conn *peer = c->peer >= 0 ? &conns[c->peer] : 0;
                if (peer && peer->used) nb_tcp_writable(&nodes[peer->node].engine, peer->id); }
        }
        for (unsigned i = 0; i < CONNS; i++) if (conns[i].used && conns[i].resume) { conns[i].resume = false; any = true; }
        if (!any && !queued && !event_count) return;
    }
}
static void run(unsigned ms)
{
    deliver_events();
    for (unsigned t = 0; t < ms; t += 10) {
        clock_ms += 10;
        for (int i = 0; i < NODES; i++) if (nodes[i].used && !nodes[i].wins_server) nb_tick(&nodes[i].engine);
        deliver_events();
    }
}
static const struct nb_ops ops_template = {0, now_cb, udp_send, tcp_connect, tcp_send, tcp_close, tcp_resume, shared_port, alloc_cb, release_cb};
static void node_init(int i, const char *address, const char *wins)
{
    nodes[i].used = true; nodes[i].address = ip(address);
    struct nb_ops ops = ops_template; ops.ctx = &nodes[i];
    nb_init(&nodes[i].engine, &ops);
    struct nb_config c = {.up = true, .address = nodes[i].address, .broadcast = broadcast_ip, .mac = {2, 0, 0, 0, 0, (uint8_t)(i + 1)}};
    if (wins) { c.wins[0] = ip(wins); c.wins_count = 1; }
    nb_configure(&nodes[i].engine, &c);
}

/* ---- request helpers ------------------------------------------------------ */
struct req { struct nb_request r; int completed; uint8_t data[140000]; };
static void complete_cb(struct nb_request *r) { ((struct req *)r->context)->completed++; }
static struct req *req(struct nb_client *c, unsigned command, const char *name, const char *callname)
{
    struct req *q = calloc(1, sizeof(*q));
    q->r.command = (uint8_t)command; q->r.client = c; q->r.complete = complete_cb; q->r.context = q;
    q->r.buffer = q->data; q->r.length = sizeof(q->data); q->r.tag = (uintptr_t)q;
    /* As netbios_user does (fx-kfix-r7): the /dev/net path marks its own
     * private resolver and preload requests. */
    q->r.privileged = command == NB_RESOLVE || command == NB_PRELOAD;
    if (name) { memset(q->r.name, ' ', 16); memcpy(q->r.name, name, strlen(name)); }
    if (callname) { memset(q->r.callname, ' ', 16); memcpy(q->r.callname, callname, strlen(callname)); }
    return q;
}
static uint8_t submit(struct nb_engine *e, struct req *q) { nb_submit(e, &q->r); return q->r.retcode; }
static uint8_t wait_for(struct req *q, unsigned ms)
{
    for (unsigned t = 0; t < ms && !q->completed; t += 10) run(10);
    return q->completed ? q->r.retcode : NB_PENDING;
}
static uint8_t addname(struct nb_engine *e, struct nb_client *c, const char *name, bool group, uint8_t *num)
{
    struct req *q = req(c, group ? NB_ADDGRNAME : NB_ADDNAME, name, 0);
    submit(e, q); uint8_t code = wait_for(q, 5000);
    if (num) *num = q->r.out_num;
    CHECK(q->completed == 1);
    free(q); return code;
}

static void test_names(void)
{
    struct nb_engine *a = &nodes[0].engine, *b = &nodes[1].engine;
    struct nb_client *ca = nb_client_open(a), *cb = nb_client_open(b), *ca2 = nb_client_open(a);
    uint8_t num = 0;
    uint64_t start = clock_ms;
    unsigned sent = nodes[0].udp_out;
    CHECK(addname(a, ca, "GAMEHOST", false, &num) == NB_GOODRET);
    CHECK(num == 2);
    CHECK(nodes[0].udp_out - sent == 3);                 /* RFC 1002: three broadcasts */
    CHECK(clock_ms - start >= 750 && clock_ms - start < 1000);
    CHECK(addname(b, cb, "GAMEHOST", false, 0) == NB_INUSE); /* defended by A */
    CHECK(addname(a, ca2, "GAMEHOST", false, 0) == NB_DUPNAME);
    CHECK(addname(a, ca, "GAMEHOST", false, 0) == NB_DUPNAME);
    CHECK(addname(a, ca, "TEAM", true, 0) == NB_GOODRET);
    CHECK(addname(b, cb, "TEAM", true, 0) == NB_GOODRET);   /* groups do not conflict */
    CHECK(addname(b, cb, "GAMEHOST", true, 0) == NB_INUSE); /* group request for a unique name */
    struct req *q = req(ca, NB_ADDNAME, "*BAD", 0); CHECK(submit(a, q) == NB_NOWILD); free(q);
    q = req(ca, NB_ADDNAME, "X", 0); q->r.lana = 1; CHECK(submit(a, q) == NB_BRIDGE); free(q);
    q = req(ca, 0x7f, 0, 0); CHECK(submit(a, q) == NB_ILLCMD); free(q);
    /* fx-kfix-r7 (review P1-1): the private commands need the privileged
     * request flag; a DOS NCB never carries it. */
    q = req(ca, NB_PRELOAD, 0, 0); q->r.privileged = false; q->r.length = 0; CHECK(submit(a, q) == NB_ILLCMD); free(q);
    q = req(ca, NB_RESOLVE, 0, "ANY"); q->r.privileged = false; CHECK(submit(a, q) == NB_ILLCMD); free(q);
    q = req(ca, NB_ENUM, 0, 0); CHECK(submit(a, q) == NB_GOODRET); CHECK(q->data[0] == 1 && q->data[1] == 0); free(q);
    q = req(ca, NB_ENUM, 0, 0); q->r.length = 10; CHECK(submit(a, q) == NB_BUFLEN); free(q);
    /* Release on client close lets another node register the name. */
    nb_client_close(a, ca);
    run(50);
    CHECK(addname(b, cb, "GAMEHOST", false, 0) == NB_GOODRET);
    nb_client_close(b, cb); nb_client_close(a, ca2);
    run(50);
}

static void test_sessions(void)
{
    struct nb_engine *a = &nodes[0].engine, *b = &nodes[1].engine;
    struct nb_client *ca = nb_client_open(a), *cb = nb_client_open(b);
    uint8_t na = 0, nb = 0;
    CHECK(addname(a, ca, "SERVER", false, &na) == NB_GOODRET);
    CHECK(addname(b, cb, "CLIENT", false, &nb) == NB_GOODRET);
    /* Not listening yet: RFC 1002 0x80 is NRC_NOCALL. */
    struct req *call = req(cb, NB_CALL, "CLIENT", "SERVER");
    submit(b, call); CHECK(wait_for(call, 10000) == NB_NOCALL); free(call);
    struct req *nobody = req(cb, NB_CALL, "CLIENT", "NOBODY");
    submit(b, nobody); CHECK(wait_for(nobody, 10000) == NB_NOCALL); free(nobody);

    struct req *listen = req(ca, NB_LISTEN, "SERVER", "*"); listen->r.rto = 4;
    CHECK(submit(a, listen) == NB_PENDING);
    call = req(cb, NB_CALL, "CLIENT", "SERVER");
    submit(b, call);
    CHECK(wait_for(call, 5000) == NB_GOODRET);
    CHECK(wait_for(listen, 100) == NB_GOODRET);
    CHECK(!memcmp(listen->r.out_callname, "CLIENT          ", 16));
    uint8_t lsn_a = listen->r.out_lsn, lsn_b = call->r.out_lsn;
    CHECK(lsn_a >= 1 && lsn_b >= 1);

    /* SEND, RECV with a short buffer (NRC_INCOMP) and the remainder. */
    struct req *send = req(cb, NB_SEND, 0, 0); send->r.lsn = lsn_b; send->r.length = 10; memcpy(send->data, "0123456789", 10);
    submit(b, send); CHECK(wait_for(send, 100) == NB_GOODRET);
    struct req *recv = req(ca, NB_RECV, 0, 0); recv->r.lsn = lsn_a; recv->r.length = 4;
    submit(a, recv); CHECK(wait_for(recv, 100) == NB_INCOMP); CHECK(recv->r.out_length == 4 && !memcmp(recv->data, "0123", 4));
    struct req *rest = req(ca, NB_RECV, 0, 0); rest->r.lsn = lsn_a;
    submit(a, rest); CHECK(wait_for(rest, 100) == NB_GOODRET); CHECK(rest->r.out_length == 6 && !memcmp(rest->data, "456789", 6));
    free(send); free(recv); free(rest);

    /* RECV time-out (ncb_rto from LISTEN, 500 ms units) leaves the session. */
    struct req *slow = req(ca, NB_RECV, 0, 0); slow->r.lsn = lsn_a;
    submit(a, slow); CHECK(wait_for(slow, 3000) == NB_CMDTMO); free(slow);

    /* A CHAINSEND larger than the queue window crosses TCP back-pressure. */
    struct req *big = req(cb, NB_CHAINSEND, 0, 0); big->r.lsn = lsn_b; big->r.length = 100000;
    for (unsigned i = 0; i < 100000; i++) big->data[i] = (uint8_t)(i * 7);
    struct req *small = req(cb, NB_SENDNA, 0, 0); small->r.lsn = lsn_b; small->r.length = 3; memcpy(small->data, "end", 3);
    submit(b, big); submit(b, small);
    struct req *any = req(ca, NB_RECVANY, 0, 0); any->r.num = na;
    submit(a, any); CHECK(wait_for(any, 2000) == NB_GOODRET);
    CHECK(any->r.out_lsn == lsn_a && any->r.out_length == 100000);
    bool same_bytes = true; for (unsigned i = 0; i < 100000; i++) if (any->data[i] != (uint8_t)(i * 7)) same_bytes = false;
    CHECK(same_bytes);
    CHECK(wait_for(big, 100) == NB_GOODRET);
    struct req *tail = req(ca, NB_RECV, 0, 0); tail->r.lsn = lsn_a;
    submit(a, tail); CHECK(wait_for(tail, 500) == NB_GOODRET); CHECK(tail->r.out_length == 3);
    CHECK(wait_for(small, 100) == NB_GOODRET);
    free(big); free(small); free(any); free(tail);

    /* Session status of the listener's name. */
    struct req *sstat = req(ca, NB_SSTAT, "SERVER", 0);
    CHECK(submit(a, sstat) == NB_GOODRET); CHECK(sstat->data[0] == na && sstat->data[1] == 1);
    CHECK(sstat->data[4] == lsn_a && sstat->data[5] == 3 && !memcmp(sstat->data + 4 + 18, "CLIENT", 6)); free(sstat);

    /* DELNAME with an active session: NRC_ACTSES, freed after the hang-up. */
    struct req *del = req(ca, NB_DELNAME, "SERVER", 0); CHECK(submit(a, del) == NB_ACTSES); free(del);

    /* Hang-up from B: A's pending RECV ends with NRC_SCLOSED, then SNUMOUT. */
    struct req *pending = req(ca, NB_RECV, 0, 0); pending->r.lsn = lsn_a; submit(a, pending);
    struct req *hang = req(cb, NB_HANGUP, 0, 0); hang->r.lsn = lsn_b;
    submit(b, hang); CHECK(wait_for(hang, 500) == NB_GOODRET);
    CHECK(wait_for(pending, 500) == NB_SCLOSED);
    struct req *after = req(ca, NB_RECV, 0, 0); after->r.lsn = lsn_a; CHECK(submit(a, after) == NB_SNUMOUT);
    struct req *astat = req(ca, NB_ASTAT, 0, "*");
    CHECK(submit(a, astat) == NB_GOODRET);
    unsigned names = astat->data[58] | astat->data[59] << 8; CHECK(names == 0); /* SERVER deleted */
    CHECK(!memcmp(astat->data, "\2\0\0\0\0\1", 6) && astat->data[8] == 0xfe);
    free(listen); free(call); free(pending); free(hang); free(after); free(astat);
    nb_client_close(a, ca); nb_client_close(b, cb); run(50);
}

static void test_local_and_cancel(void)
{
    struct nb_engine *a = &nodes[0].engine;
    struct nb_client *c1 = nb_client_open(a), *c2 = nb_client_open(a);
    CHECK(addname(a, c1, "ALPHA", false, 0) == NB_GOODRET);
    CHECK(addname(a, c2, "BETA", false, 0) == NB_GOODRET);
    struct req *listen = req(c1, NB_LISTEN, "ALPHA", "BETA"); submit(a, listen);
    struct req *call = req(c2, NB_CALL, "BETA", "ALPHA");
    CHECK(submit(a, call) == NB_GOODRET); CHECK(listen->completed && listen->r.retcode == NB_GOODRET);
    struct req *recv = req(c1, NB_RECV, 0, 0); recv->r.lsn = listen->r.out_lsn; submit(a, recv);
    struct req *send = req(c2, NB_SEND, 0, 0); send->r.lsn = call->r.out_lsn; send->r.length = 5; memcpy(send->data, "local", 5);
    CHECK(submit(a, send) == NB_GOODRET);
    CHECK(recv->completed && recv->r.retcode == NB_GOODRET && !memcmp(recv->data, "local", 5));
    /* Cancel a pending RECV; cancelling it again finds nothing. */
    struct req *pending = req(c1, NB_RECV, 0, 0); pending->r.lsn = listen->r.out_lsn; submit(a, pending);
    struct req *cancel = req(c1, NB_CANCEL, 0, 0); cancel->r.cancel = (uintptr_t)pending;
    CHECK(submit(a, cancel) == NB_GOODRET); CHECK(pending->completed && pending->r.retcode == NB_CMDCAN);
    struct req *again = req(c1, NB_CANCEL, 0, 0); again->r.cancel = (uintptr_t)pending;
    CHECK(submit(a, again) == NB_CANOCCR);
    /* Another environment cannot cancel c1's command. */
    struct req *other = req(c1, NB_RECV, 0, 0); other->r.lsn = listen->r.out_lsn; submit(a, other);
    struct req *foreign = req(c2, NB_CANCEL, 0, 0); foreign->r.cancel = (uintptr_t)other;
    CHECK(submit(a, foreign) == NB_CANOCCR); CHECK(!other->completed);
    /* An ADDNAME in progress cannot be cancelled. */
    struct req *add = req(c1, NB_ADDNAME, "GAMMA", 0); submit(a, add);
    struct req *bad = req(c1, NB_CANCEL, 0, 0); bad->r.cancel = (uintptr_t)add; CHECK(submit(a, bad) == NB_CANCEL_BAD);
    /* RESET cancels every outstanding command of the environment. */
    struct req *reset = req(c1, NB_RESET, 0, 0); reset->r.callname[0] = 4; reset->r.callname[2] = 3;
    CHECK(submit(a, reset) == NB_GOODRET);
    CHECK(other->completed && other->r.retcode == NB_CMDCAN);
    CHECK(add->completed && add->r.retcode == NB_CMDCAN);
    /* c2's session was aborted by c1's reset. */
    struct req *gone = req(c2, NB_RECV, 0, 0); gone->r.lsn = call->r.out_lsn;
    CHECK(submit(a, gone) == NB_SABORT);
    /* The reset limits apply: three names. */
    CHECK(addname(a, c1, "N1", false, 0) == NB_GOODRET);
    CHECK(addname(a, c1, "N2", false, 0) == NB_GOODRET);
    CHECK(addname(a, c1, "N3", false, 0) == NB_GOODRET);
    CHECK(addname(a, c1, "N4", false, 0) == NB_NAMTFUL);
    free(listen); free(call); free(recv); free(send); free(pending); free(cancel); free(again); free(other); free(foreign);
    free(add); free(bad); free(reset); free(gone);
    nb_client_close(a, c1); nb_client_close(a, c2); run(50);
}

static void test_datagrams_and_status(void)
{
    struct nb_engine *a = &nodes[0].engine, *b = &nodes[1].engine;
    struct nb_client *ca = nb_client_open(a), *cb = nb_client_open(b);
    uint8_t na = 0, nb = 0;
    CHECK(addname(a, ca, "PLAYER1", false, &na) == NB_GOODRET);
    CHECK(addname(b, cb, "PLAYER2", false, &nb) == NB_GOODRET);
    struct req *dgrecv = req(ca, NB_DGRECV, 0, 0); dgrecv->r.num = na; submit(a, dgrecv);
    struct req *dgsend = req(cb, NB_DGSEND, 0, "PLAYER1"); dgsend->r.num = nb; dgsend->r.length = 4; memcpy(dgsend->data, "ping", 4);
    submit(b, dgsend); CHECK(wait_for(dgsend, 3000) == NB_GOODRET);
    CHECK(wait_for(dgrecv, 100) == NB_GOODRET);
    CHECK(dgrecv->r.out_length == 4 && !memcmp(dgrecv->data, "ping", 4) && !memcmp(dgrecv->r.out_callname, "PLAYER2", 7));
    /* Broadcast: every pending receive-broadcast, local sender included. */
    struct req *bca = req(ca, NB_DGRECVBC, 0, 0); bca->r.num = na; submit(a, bca);
    struct req *bcb = req(cb, NB_DGRECVBC, 0, 0); bcb->r.num = nb; submit(b, bcb);
    struct req *bc = req(cb, NB_DGSENDBC, 0, 0); bc->r.num = nb; bc->r.length = 5; memcpy(bc->data, "hello", 5);
    CHECK(submit(b, bc) == NB_GOODRET);
    CHECK(wait_for(bca, 200) == NB_GOODRET && !memcmp(bca->data, "hello", 5));
    CHECK(bcb->completed && bcb->r.retcode == NB_GOODRET);
    struct req *toobig = req(cb, NB_DGSEND, 0, "PLAYER1"); toobig->r.num = nb; toobig->r.length = 513;
    CHECK(submit(b, toobig) == NB_BUFLEN);
    struct req *badnum = req(cb, NB_DGSEND, 0, "PLAYER1"); badnum->r.num = 77; badnum->r.length = 1;
    CHECK(submit(b, badnum) == NB_ILLNN);
    /* Remote adapter status (RFC 1002 NODE STATUS) and FINDNAME. */
    struct req *astat = req(cb, NB_ASTAT, 0, "PLAYER1");
    submit(b, astat); CHECK(wait_for(astat, 5000) == NB_GOODRET);
    CHECK(!memcmp(astat->data, "\2\0\0\0\0\1", 6));
    CHECK(astat->data[58] == 1 && !memcmp(astat->data + 60, "PLAYER1", 7) && astat->data[60 + 17] == 0x04);
    struct req *find = req(cb, NB_FINDNAME, 0, "PLAYER1");
    submit(b, find); CHECK(wait_for(find, 5000) == NB_GOODRET);
    CHECK(find->data[0] == 1 && find->data[3] == 0 && !memcmp(find->data + 4 + 11, &nodes[0].address, 4));
    struct req *missing = req(cb, NB_FINDNAME, 0, "MISSING");
    submit(b, missing); CHECK(wait_for(missing, 5000) == NB_CMDTMO);
    free(dgrecv); free(dgsend); free(bca); free(bcb); free(bc); free(toobig); free(badnum); free(astat); free(find); free(missing);
    nb_client_close(a, ca); nb_client_close(b, cb); run(50);
}

static void test_wins_and_retarget(void)
{
    /* Node 2 is H-node with WINS at node 4; node 3 is H-node too. */
    struct nb_engine *c = &nodes[2].engine, *d = &nodes[3].engine, *a = &nodes[0].engine;
    struct nb_client *cc = nb_client_open(c), *cd = nb_client_open(d), *ca = nb_client_open(a);
    unsigned requests = wins_requests, broadcasts = nodes[2].udp_out;
    CHECK(addname(c, cc, "WINSNAME", false, 0) == NB_GOODRET);
    CHECK(wins_requests == requests + 1 && nodes[2].udp_out == broadcasts + 1); /* unicast to WINS only */
    CHECK(addname(d, cd, "WINSNAME", false, 0) == NB_INUSE);                  /* WINS ACT_ERR */
    /* Lose every broadcast: H-node still resolves through WINS. */
    lost_broadcasts = 1000;
    struct req *resolve = req(cd, NB_RESOLVE, 0, "WINSNAME"); resolve->r.length = 16;
    submit(d, resolve); CHECK(wait_for(resolve, 5000) == NB_GOODRET);
    CHECK(resolve->r.out_length == 4 && !memcmp(resolve->data, &nodes[2].address, 4));
    lost_broadcasts = 0;
    /* WINS does not know a B-node name: negative answer, then broadcast. */
    CHECK(addname(a, ca, "BNODE", false, 0) == NB_GOODRET);
    struct req *fallback = req(cd, NB_RESOLVE, 0, "BNODE"); fallback->r.length = 16;
    submit(d, fallback); CHECK(wait_for(fallback, 8000) == NB_GOODRET);
    CHECK(!memcmp(fallback->data, &nodes[0].address, 4));
    /* Retarget: node 0's port 139 belongs to the sharing server. */
    nodes[0].retarget_139 = true;
    struct req *listen = req(ca, NB_LISTEN, "BNODE", "*"); submit(a, listen);
    CHECK(addname(d, cd, "CALLER", false, 0) == NB_GOODRET);
    struct req *call = req(cd, NB_CALL, "CALLER", "BNODE");
    submit(d, call); CHECK(wait_for(call, 5000) == NB_GOODRET);
    CHECK(wait_for(listen, 100) == NB_GOODRET && !memcmp(listen->r.out_callname, "CALLER", 6));
    nodes[0].retarget_139 = false;
    free(resolve); free(fallback); free(listen); free(call);
    nb_client_close(c, cc); nb_client_close(d, cd); nb_client_close(a, ca); run(50);
}

static void test_send_timeout(void)
{
    struct nb_engine *a = &nodes[0].engine, *b = &nodes[1].engine;
    struct nb_client *ca = nb_client_open(a), *cb = nb_client_open(b);
    CHECK(addname(a, ca, "SINK", false, 0) == NB_GOODRET);
    CHECK(addname(b, cb, "SOURCE", false, 0) == NB_GOODRET);
    struct req *listen = req(ca, NB_LISTEN, "SINK", "*"); submit(a, listen);
    struct req *call = req(cb, NB_CALL, "SOURCE", "SINK"); call->r.sto = 2;
    submit(b, call); CHECK(wait_for(call, 5000) == NB_GOODRET);
    /* The sink never receives: its queue and the TCP window fill up. */
    struct req *sends[6]; uint8_t last = NB_PENDING;
    for (int i = 0; i < 6; i++) { sends[i] = req(cb, NB_SEND, 0, 0); sends[i]->r.lsn = call->r.out_lsn; sends[i]->r.length = 60000; submit(b, sends[i]); }
    run(3000);
    for (int i = 0; i < 6; i++) if (sends[i]->completed && sends[i]->r.retcode != NB_GOODRET) { last = sends[i]->r.retcode; break; }
    CHECK(last == NB_CMDTMO);
    struct req *after = req(cb, NB_SEND, 0, 0); after->r.lsn = call->r.out_lsn; after->r.length = 1;
    uint8_t code = submit(b, after); CHECK(code == NB_SABORT || code == NB_SNUMOUT);
    for (int i = 0; i < 6; i++) { CHECK(sends[i]->completed); free(sends[i]); }
    free(listen); free(call); free(after);
    nb_client_close(a, ca); nb_client_close(b, cb); run(100);
}

/* fx-bc-nw6: node types (RFC 1001 10.0, Windows 98 MSTCP NodeType). */
static void configure_node(int i, unsigned node, bool wins)
{
    struct nb_config c = {.up = true, .address = nodes[i].address, .broadcast = broadcast_ip, .mac = {2, 0, 0, 0, 0, (uint8_t)(i + 1)}, .node = (uint8_t)node};
    if (wins) { c.wins[0] = ip("10.0.0.9"); c.wins_count = 1; }
    nb_configure(&nodes[i].engine, &c);
}
static struct req *resolve_name(struct nb_engine *e, struct nb_client *c, const char *name, unsigned ms)
{
    struct req *q = req(c, NB_RESOLVE, 0, name); q->r.length = 16; submit(e, q); wait_for(q, ms); return q;
}
static void wins_only(const char *name, const char *address)
{
    memset(wins_db[wins_count].name, ' ', 15); memcpy(wins_db[wins_count].name, name, strlen(name));
    wins_db[wins_count].name[15] = 0x20; wins_db[wins_count].address = ip(address); wins_db[wins_count++].group = false;
}
/* Answers stay in the name cache for six minutes (Windows 98 CacheTimeout
 * default 360,000 ms): let them expire. */
static void expire_cache(void) { clock_ms += 361000; run(20); }
static void test_node_types(void)
{
    struct nb_engine *a = &nodes[0].engine, *d = &nodes[3].engine;
    struct nb_client *ca = nb_client_open(a), *cd = nb_client_open(d);
    uint32_t elsewhere = ip("10.0.0.77");
    /* DUAL answers broadcasts from node 0 and is known to WINS elsewhere. */
    CHECK(addname(a, ca, "DUAL", false, 0) == NB_GOODRET); wins_only("DUAL", "10.0.0.77"); wins_only("FARAWAY", "10.0.0.78");
    /* h-node: WINS first. */
    configure_node(3, 8, true);
    struct req *q = resolve_name(d, cd, "DUAL", 8000);
    CHECK(q->completed && q->r.retcode == NB_GOODRET && !memcmp(q->data, &elsewhere, 4)); free(q);
    /* m-node: broadcast first, WINS after three broadcast time-outs. */
    configure_node(3, 4, true); expire_cache();
    q = resolve_name(d, cd, "DUAL", 8000);
    CHECK(q->completed && q->r.retcode == NB_GOODRET && !memcmp(q->data, &nodes[0].address, 4)); free(q);
    unsigned requests = wins_requests, sent = nodes[3].udp_out; uint64_t start = clock_ms;
    q = resolve_name(d, cd, "FARAWAY", 8000);
    CHECK(q->completed && q->r.retcode == NB_GOODRET && clock_ms - start >= 2250 && wins_requests == requests + 1 && nodes[3].udp_out == sent + 4);
    free(q);
    /* m-node registration: broadcast (no defence), then WINS, ONT = 10. */
    requests = wins_requests; sent = nodes[3].udp_out; start = clock_ms;
    CHECK(addname(d, cd, "MIXED", false, 0) == NB_GOODRET);
    CHECK(nodes[3].udp_out == sent + 4 && wins_requests == requests + 1 && wins_last_ont == 0x40 && clock_ms - start >= 750);
    /* p-node: WINS only. A broadcast-only name stays unresolved, unasked. */
    configure_node(3, 2, true);
    CHECK(addname(a, ca, "BCASTONLY", false, 0) == NB_GOODRET);
    requests = wins_requests; sent = nodes[3].udp_out;
    q = resolve_name(d, cd, "BCASTONLY", 8000);
    CHECK(q->completed && q->r.retcode != NB_GOODRET && wins_requests == requests + 1 && nodes[3].udp_out == sent + 1); free(q);
    /* The same answer without an RR ends the query too. */
    wins_negative_without_rr = true; requests = wins_requests; sent = nodes[3].udp_out; uint64_t asked = clock_ms;
    q = resolve_name(d, cd, "BCASTONLY", 8000);
    CHECK(q->completed && q->r.retcode != NB_GOODRET && wins_requests == requests + 1 && nodes[3].udp_out == sent + 1 && clock_ms - asked < 750);
    free(q); wins_negative_without_rr = false;
    sent = nodes[3].udp_out; CHECK(addname(d, cd, "POINT", false, 0) == NB_GOODRET);
    CHECK(nodes[3].udp_out == sent + 1 && wins_last_ont == 0x20);
    /* p-node without WINS servers: nothing is sent, the query fails. */
    configure_node(3, 2, false); expire_cache(); sent = nodes[3].udp_out;
    q = resolve_name(d, cd, "DUAL", 1000); CHECK(q->completed && q->r.retcode != NB_GOODRET && nodes[3].udp_out == sent); free(q);
    /* b-node: broadcast only even with a WINS server configured. */
    configure_node(3, 1, true); expire_cache(); requests = wins_requests;
    q = resolve_name(d, cd, "FARAWAY", 8000); CHECK(q->completed && q->r.retcode != NB_GOODRET && wins_requests == requests); free(q);
    /* fx-resolvqual: an answer is reused from the cache for 360 s, no packet
     * sent; at 360 s it has expired and the name is asked for again. */
    configure_node(3, 8, true); expire_cache();
    q = resolve_name(d, cd, "FARAWAY", 8000); CHECK(q->completed && q->r.retcode == NB_GOODRET); free(q);
    requests = wins_requests; sent = nodes[3].udp_out; clock_ms += 359000; run(20);
    q = resolve_name(d, cd, "FARAWAY", 100);
    CHECK(q->completed && q->r.retcode == NB_GOODRET && wins_requests == requests && nodes[3].udp_out == sent); free(q);
    clock_ms += 1500; run(20);
    q = resolve_name(d, cd, "FARAWAY", 8000);
    CHECK(q->completed && q->r.retcode == NB_GOODRET && wins_requests == requests + 1); free(q);
    configure_node(3, 0, true);
    nb_client_close(a, ca); nb_client_close(d, cd); run(100);
}

/* fx-bc-net7 (NW-6): NBTSTAT -R / VNBT start: LMHOSTS #PRE entries become
 * permanent entries of the shared cache, answered without any query. */
static void preload_record(struct nb_preload *p, const char *name, const char *address, uint32_t group)
{ memset(p, 0, sizeof(*p)); memset(p->name, ' ', 15); memcpy(p->name, name, strlen(name)); p->name[15] = 0x20; p->address = ip(address); p->group = group; }
static uint8_t preload(struct nb_engine *e, struct nb_client *c, const struct nb_preload *list, unsigned bytes, unsigned *loaded)
{
    struct req *q = req(c, NB_PRELOAD, 0, 0); memcpy(q->data, list, bytes); q->r.length = bytes;
    uint8_t r = submit(e, q); CHECK(q->completed); if (loaded) *loaded = q->r.out_num; free(q); return r;
}
static void test_preload(void)
{
    struct nb_engine *a = &nodes[0].engine, *d = &nodes[3].engine;
    struct nb_client *ca = nb_client_open(a), *cd = nb_client_open(d);
    configure_node(3, 8, true);
    CHECK(addname(a, ca, "LIVEPRE", false, 0) == NB_GOODRET);
    struct nb_preload list[NB_PRELOAD_MAX + 1]; unsigned loaded = 0;
    preload_record(&list[0], "PRENAME", "10.0.0.50", 0);
    preload_record(&list[1], "LIVEPRE", "10.0.0.60", 0);   /* a #PRE line wins over the network's answer */
    preload_record(&list[2], "PRENAME", "10.0.0.51", 0);   /* a repeated name keeps its first line */
    preload_record(&list[3], "TEAM", "10.0.0.52", 1);
    CHECK(preload(d, cd, list, 4 * sizeof(list[0]), &loaded) == NB_GOODRET && loaded == 3);
    unsigned sent = nodes[3].udp_out, requests = wins_requests;
    struct req *q = resolve_name(d, cd, "PRENAME", 1000);
    uint32_t want = ip("10.0.0.50");
    CHECK(q->completed && q->r.retcode == NB_GOODRET && !memcmp(q->data, &want, 4)); free(q);
    want = ip("10.0.0.60"); q = resolve_name(d, cd, "LIVEPRE", 1000);
    CHECK(q->completed && q->r.retcode == NB_GOODRET && !memcmp(q->data, &want, 4) && q->r.out_num == 0); free(q);
    q = resolve_name(d, cd, "TEAM", 1000); CHECK(q->completed && q->r.retcode == NB_GOODRET && q->r.out_num == 1); free(q);
    CHECK(nodes[3].udp_out == sent && wins_requests == requests);   /* no query at all */
    /* Preloaded entries never expire. */
    expire_cache(); want = ip("10.0.0.50"); q = resolve_name(d, cd, "PRENAME", 1000);
    CHECK(q->completed && q->r.retcode == NB_GOODRET && !memcmp(q->data, &want, 4) && nodes[3].udp_out == sent); free(q);
    /* Malformed lists change nothing. */
    CHECK(preload(d, cd, list, 3, 0) == NB_BUFLEN);
    for (unsigned i = 0; i <= NB_PRELOAD_MAX; i++) { char name[16]; snprintf(name, sizeof(name), "MANY%u", i); preload_record(&list[i], name, "10.0.1.1", 0); }
    CHECK(preload(d, cd, list, (NB_PRELOAD_MAX + 1) * sizeof(list[0]), 0) == NB_BUFLEN);
    preload_record(&list[0], "ZERO", "0.0.0.0", 0); CHECK(preload(d, cd, list, sizeof(list[0]), 0) == NB_ILLNN);
    preload_record(&list[0], "*", "10.0.0.5", 0); CHECK(preload(d, cd, list, sizeof(list[0]), 0) == NB_ILLNN);
    q = resolve_name(d, cd, "PRENAME", 1000); CHECK(q->completed && q->r.retcode == NB_GOODRET); free(q);
    /* The full table holds while answers keep arriving; an empty preload purges it. */
    for (unsigned i = 0; i < NB_PRELOAD_MAX; i++) { char name[16]; snprintf(name, sizeof(name), "KEEP%u", i); preload_record(&list[i], name, "10.0.2.1", 0); }
    CHECK(preload(d, cd, list, NB_PRELOAD_MAX * sizeof(list[0]), &loaded) == NB_GOODRET && loaded == NB_PRELOAD_MAX);
    for (unsigned i = 0; i < 20; i++) { char name[16]; snprintf(name, sizeof(name), "DYN%u", i);
        wins_only(name, "10.0.3.1"); q = resolve_name(d, cd, name, 8000); CHECK(q->r.retcode == NB_GOODRET); free(q); }
    sent = nodes[3].udp_out; q = resolve_name(d, cd, "KEEP0", 1000); CHECK(q->r.retcode == NB_GOODRET && nodes[3].udp_out == sent); free(q);
    q = resolve_name(d, cd, "KEEP15", 1000); CHECK(q->r.retcode == NB_GOODRET && nodes[3].udp_out == sent); free(q);
    CHECK(preload(d, cd, list, 0, &loaded) == NB_GOODRET && !loaded);
    sent = nodes[3].udp_out; q = resolve_name(d, cd, "KEEP0", 8000); CHECK(q->r.retcode != NB_GOODRET && nodes[3].udp_out > sent); free(q);
    configure_node(3, 0, true);
    nb_client_close(a, ca); nb_client_close(d, cd); run(100);
}

int main(void)
{
    broadcast_ip = ip("10.0.0.255");
    node_init(0, "10.0.0.1", 0);
    node_init(1, "10.0.0.2", 0);
    node_init(2, "10.0.0.3", "10.0.0.9");
    node_init(3, "10.0.0.4", "10.0.0.9");
    nodes[4].used = true; nodes[4].wins_server = true; nodes[4].address = ip("10.0.0.9");
    for (unsigned i = 0; i < CONNS; i++) conns[i].peer = -1;
    test_names();
    test_sessions();
    test_local_and_cancel();
    test_datagrams_and_status();
    test_wins_and_retarget();
    test_send_timeout();
    test_node_types();
    test_preload();
    for (unsigned i = 0; i < CONNS; i++) if (conns[i].used) conn_free(&conns[i]);
    if (failures) { fprintf(stderr, "netbios_test: %d failure(s)\n", failures); return 1; }
    puts("PASS netbios engine: names, defence, WINS H-node, sessions, retarget, datagrams, status, cancel, reset, time-outs, b/p/m/h node types, #PRE preload");
    return 0;
}
