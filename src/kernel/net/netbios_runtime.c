/* Kernel NetBIOS-over-TCP runtime: the machine's one NCB engine (netbios.c)
 * on the lwIP tcpip thread, the Win32 NET_NETBIOS control on /dev/net and
 * the DOS VM entry points used by INT 5Ch (vm/dosvm_netbios.c).
 *
 * Port ownership: the file-sharing server (apps/netshare) owns UDP 137/138
 * and TCP 139 while it runs. The engine reads name and datagram packets in
 * the IP input hook before UDP demultiplexing and lets them through to that
 * socket; it sends from 137/138 through unbound PCBs. Its session listener
 * is TCP 7139, which the sharing server names in RFC 1002 SESSION RETARGET
 * responses, and TCP 139 itself while no socket wants that port.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "lwip/tcpip.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/timeouts.h"
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/signal.h>
#include <ciuki/process.h>
#include <ciuki/security.h>
#include <ciuki/uaddr.h>
#include <ciuki/kheap_limits.h>
#include "../fs/fs_port.h"
#include "../fs/network_runtime.h"
#include "netbios.h"
#include "netbios_runtime.h"

#define CONNS 96u
struct conn { bool used, connecting; uint32_t id; struct tcp_pcb *pcb; struct pbuf *pending; };
struct described { struct file_description *owner; struct nb_client *client; };
static struct nb_engine *engine;
static struct conn conns[CONNS];
static struct described described[NB_CLIENTS];
static struct udp_pcb *name_pcb, *datagram_pcb;
static struct tcp_pcb *listen_alt, *listen_session;
static uint64_t yield_until, configured_at;
static uint32_t next_id = 1;
static uint8_t packet[1500];

/* ---- engine operations (tcpip thread) ------------------------------------ */
static uint64_t op_now(void *ctx) { (void)ctx; return cu_now(); }
static void *op_alloc(void *ctx, size_t n)
{ (void)ctx; return n <= KHEAP_MAX_REQUEST ? (kzalloc)(n) : fs_contig_alloc(n); }
static void op_release(void *ctx, void *p, size_t n)
{ (void)ctx; if (!p) return; if (n <= KHEAP_MAX_REQUEST) kfree(p); else fs_contig_free(p, n); }
static void op_udp_send(void *ctx, uint32_t to, uint16_t port, uint16_t source, const void *data, unsigned n)
{
    (void)ctx;
    struct udp_pcb *pcb = source == NB_NAME_PORT ? name_pcb : datagram_pcb;
    if (!pcb || n > 1472) return;
    struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)n, PBUF_RAM);
    if (!p) return;
    memcpy(p->payload, data, n);
    ip_addr_t target; ip_addr_set_ip4_u32(&target, to);
    (void)udp_sendto(pcb, p, &target, port);
    pbuf_free(p);
}
static struct conn *conn_find(uint32_t id)
{
    for (unsigned i = 0; i < CONNS; i++) if (conns[i].used && conns[i].id == id) return &conns[i];
    return 0;
}
static struct conn *conn_new(void)
{
    for (unsigned i = 0; i < CONNS; i++) if (!conns[i].used) {
        conns[i] = (struct conn){.used = true, .id = next_id++};
        if (!next_id) next_id = 1;
        return &conns[i];
    }
    return 0;
}
static void conn_detach(struct conn *c)
{
    if (c->pcb) { tcp_arg(c->pcb, 0); tcp_recv(c->pcb, 0); tcp_sent(c->pcb, 0); tcp_err(c->pcb, 0); }
    if (c->pending) pbuf_free(c->pending);
    *c = (struct conn){0};
}
/* lwIP forbids tcp_abort of the PCB whose callback is running unless that
 * callback returns ERR_ABRT: an abort the engine requests meanwhile is
 * deferred to the callback's return. */
static struct tcp_pcb *active_pcb;
static bool active_aborted;
static void enter(struct tcp_pcb *pcb) { active_pcb = pcb; active_aborted = false; }
static err_t leave(struct tcp_pcb *pcb)
{
    bool aborted = active_aborted; active_pcb = 0; active_aborted = false;
    if (aborted) { tcp_abort(pcb); return ERR_ABRT; }
    return ERR_OK;
}
static void feed(struct conn *c)
{
    uint32_t id = c->id; struct tcp_pcb *pcb = c->pcb; unsigned total = 0;
    struct pbuf *p = c->pending; c->pending = 0;
    while (p) {
        unsigned n = nb_tcp_input(engine, id, p->payload, p->len);
        c = conn_find(id);
        if (!c) { pbuf_free(p); return; } /* the engine closed it */
        total += n;
        if (n < p->len) { c->pending = pbuf_free_header(p, (u16_t)n); break; }
        struct pbuf *next = p->next;
        if (next) pbuf_ref(next);
        pbuf_free(p); p = next;
    }
    if (total && pcb) tcp_recved(pcb, (u16_t)total);
}
static err_t on_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    (void)err;
    struct conn *c = arg;
    if (!c || !c->used) { if (p) pbuf_free(p); return ERR_OK; }
    enter(pcb);
    if (!p) {
        uint32_t id = c->id; conn_detach(c);
        if (tcp_close(pcb) != ERR_OK) active_aborted = true;
        nb_tcp_closed(engine, id, false);
        return leave(pcb);
    }
    if (c->pending) pbuf_cat(c->pending, p);
    else { c->pending = p; feed(c); }
    return leave(pcb);
}
static err_t on_sent(void *arg, struct tcp_pcb *pcb, u16_t n)
{
    (void)n; struct conn *c = arg;
    if (!c || !c->used) return ERR_OK;
    enter(pcb); nb_tcp_writable(engine, c->id); return leave(pcb);
}
static void on_err(void *arg, err_t err)
{
    (void)err;
    struct conn *c = arg; if (!c || !c->used) return;
    uint32_t id = c->id; bool connecting = c->connecting;
    c->pcb = 0; conn_detach(c);
    if (connecting) nb_tcp_connected(engine, id, -ECONNREFUSED); else nb_tcp_closed(engine, id, true);
}
static void wire(struct conn *c, struct tcp_pcb *pcb)
{ c->pcb = pcb; tcp_arg(pcb, c); tcp_recv(pcb, on_recv); tcp_sent(pcb, on_sent); tcp_err(pcb, on_err); }
static err_t on_connected(void *arg, struct tcp_pcb *pcb, err_t err)
{
    struct conn *c = arg;
    if (!c || !c->used) return ERR_OK;
    enter(pcb); c->connecting = false; nb_tcp_connected(engine, c->id, err ? -ECONNREFUSED : 0);
    return leave(pcb);
}
static err_t on_accept(void *arg, struct tcp_pcb *pcb, err_t err)
{
    (void)arg;
    if (err || !pcb || !engine) return ERR_VAL;
    struct conn *c = conn_new();
    if (!c) { tcp_abort(pcb); return ERR_ABRT; }
    wire(c, pcb);
    enter(pcb); nb_tcp_accepted(engine, c->id, ip4_addr_get_u32(ip_2_ip4(&pcb->remote_ip)));
    return leave(pcb);
}
static int op_connect(void *ctx, uint32_t ip, uint16_t port, uint32_t *out)
{
    (void)ctx;
    struct conn *c = conn_new(); if (!c) return -ENOMEM;
    struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (!pcb) { *c = (struct conn){0}; return -ENOMEM; }
    wire(c, pcb); c->connecting = true;
    ip_addr_t target; ip_addr_set_ip4_u32(&target, ip);
    if (tcp_connect(pcb, &target, port, on_connected) != ERR_OK) { conn_detach(c); tcp_abort(pcb); return -EIO; }
    *out = c->id; return 0;
}
static int op_send(void *ctx, uint32_t id, const void *data, unsigned n)
{
    (void)ctx;
    struct conn *c = conn_find(id); if (!c || !c->pcb || c->connecting) return -ENOTCONN;
    unsigned room = tcp_sndbuf(c->pcb);
    if (n > room) n = room;
    if (n > 0xffff) n = 0xffff;
    if (!n || tcp_sndqueuelen(c->pcb) >= TCP_SND_QUEUELEN - 1) return 0;
    err_t e = tcp_write(c->pcb, data, (u16_t)n, TCP_WRITE_FLAG_COPY);
    if (e == ERR_MEM) return 0;
    if (e) return -EIO;
    tcp_output(c->pcb); return (int)n;
}
static void op_close(void *ctx, uint32_t id, bool abort)
{
    (void)ctx;
    struct conn *c = conn_find(id); if (!c) return;
    struct tcp_pcb *pcb = c->pcb; conn_detach(c);
    if (!pcb) return;
    if (!abort && tcp_close(pcb) == ERR_OK) return;
    if (pcb == active_pcb) active_aborted = true; else tcp_abort(pcb);
}
static void resume_core(void *arg)
{ struct conn *c = conn_find((uint32_t)(uintptr_t)arg); if (c && c->pending) feed(c); }
static void op_resume(void *ctx, uint32_t id)
{ (void)ctx; (void)tcpip_try_callback(resume_core, (void *)(uintptr_t)id); }
static bool bound(unsigned port)
{
    for (struct udp_pcb *p = udp_pcbs; p; p = p->next) if (p->local_port == port) return true;
    return false;
}
static bool op_shared(void *ctx, unsigned port) { (void)ctx; return bound(port); }

/* ---- configuration, listeners, timer ------------------------------------- */
static void configure_core(void)
{
    struct nb_config c = {0};
    struct netif *n;
    NETIF_FOREACH(n) {
        if (n->name[0] != 'e' || n->name[1] != 'n' || !netif_is_up(n) || !netif_is_link_up(n)) continue;
        uint32_t address = ip4_addr_get_u32(netif_ip4_addr(n)), mask = ip4_addr_get_u32(netif_ip4_netmask(n));
        if (!address) continue;
        c.up = true; c.address = address; c.broadcast = address | ~mask;
        memcpy(c.mac, n->hwaddr, 6);
        break;
    }
    if (!c.up) {
        /* Without an adapter, sessions and datagrams between local names
         * still work; adapter status reports the first NIC's address. */
        NETIF_FOREACH(n) if (n->name[0] == 'e' && n->name[1] == 'n') { memcpy(c.mac, n->hwaddr, 6); break; }
    }
    uint32_t wins[NB_WINS] = {0}; char scope[64] = {0}; unsigned node = 0;
    c.wins_count = network_name_policy_node(wins, scope, &node);
    c.node = (uint8_t)node;
    if (c.wins_count > NB_WINS) c.wins_count = NB_WINS;
    memcpy(c.wins, wins, sizeof(wins)); memcpy(c.scope, scope, sizeof(scope)); c.scope[63] = 0;
    nb_configure(engine, &c);
}
static void session_listener_core(void)
{
    if (listen_session || cu_now() < yield_until) return;
    struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (!pcb) return;
    /* No SO_REUSEADDR: a socket that owns 139 keeps it. */
    if (tcp_bind(pcb, IP4_ADDR_ANY, NB_SESSION_PORT) != ERR_OK) { tcp_abort(pcb); return; }
    struct tcp_pcb *l = tcp_listen_with_backlog(pcb, 4);
    if (!l) { tcp_abort(pcb); return; }
    listen_session = l; tcp_accept(l, on_accept);
}
static void tick_core(void *arg)
{
    (void)arg;
    if (!engine) return;
    uint64_t t = cu_now();
    if (t >= configured_at) { configured_at = t + 2000; configure_core(); session_listener_core(); }
    nb_tick(engine);
    sys_timeout(100, tick_core, 0);
}
static void start_core(void *arg)
{
    int *result = arg;
    if (engine) { *result = 0; return; }
    struct nb_engine *e = fs_contig_alloc(sizeof(*e));
    if (!e) { *result = -ENOMEM; return; }
    static const struct nb_ops ops = {0, op_now, op_udp_send, op_connect, op_send, op_close, op_resume, op_shared, op_alloc, op_release};
    nb_init(e, &ops);
    name_pcb = udp_new_ip_type(IPADDR_TYPE_V4); datagram_pcb = udp_new_ip_type(IPADDR_TYPE_V4);
    if (!name_pcb || !datagram_pcb) {
        if (name_pcb) udp_remove(name_pcb);
        if (datagram_pcb) udp_remove(datagram_pcb);
        name_pcb = datagram_pcb = 0; fs_contig_free(e, sizeof(*e)); *result = -ENOMEM; return;
    }
    /* Send-only PCBs: a set local port without udp_bind stays out of the
     * input list (lwIP udp_sendto_if_src binds only when the port is 0). */
    name_pcb->local_port = NB_NAME_PORT; datagram_pcb->local_port = NB_DATAGRAM_PORT;
    ip_set_option(name_pcb, SOF_BROADCAST); ip_set_option(datagram_pcb, SOF_BROADCAST);
    engine = e;
    struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (pcb && tcp_bind(pcb, IP4_ADDR_ANY, NB_RETARGET_PORT) == ERR_OK) {
        listen_alt = tcp_listen_with_backlog(pcb, 4);
        if (listen_alt) tcp_accept(listen_alt, on_accept); else tcp_abort(pcb);
    } else if (pcb) tcp_abort(pcb);
    configured_at = 0;
    sys_timeout(100, tick_core, 0);
    *result = 0;
}
int netbios_start(void)
{
    if (__atomic_load_n(&engine, __ATOMIC_ACQUIRE)) return 0;
    extern int net_stack_init(void);
    int e = net_stack_init(); if (e) return e;
    int result = -EIO;
    if (tcpip_callback_wait(start_core, &result) != ERR_OK) return -EIO;
    return result;
}
/* sockets.c: a socket is about to bind TCP 139 (the sharing server). */
static void yield_core(void *arg)
{
    (void)arg;
    yield_until = cu_now() + 4000;
    if (listen_session) { tcp_accept(listen_session, 0); tcp_close(listen_session); listen_session = 0; }
}
void net_nbt_session_yield(void)
{
    if (__atomic_load_n(&engine, __ATOMIC_ACQUIRE)) (void)tcpip_callback_wait(yield_core, 0);
}

/* ---- IP input hook (tcpip thread) ---------------------------------------- */
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static bool udp_checksum_ok(const uint8_t *ip, const uint8_t *udp, unsigned bytes)
{
    if (!be16(udp + 6)) return true;
    uint32_t sum = 0;
    for (unsigned i = 12; i < 20; i += 2) sum += be16(ip + i);
    sum += 17 + bytes;
    for (unsigned i = 0; i + 1 < bytes; i += 2) sum += be16(udp + i);
    if (bytes & 1) sum += (uint32_t)udp[bytes - 1] << 8;
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return sum == 0xffff;
}
int ciuki_nbt_input(struct pbuf *p, struct netif *in)
{
    static uint8_t header[60];
    if (!engine || !p || p->tot_len < 28) return 0;
    if (pbuf_copy_partial(p, header, 20, 0) != 20 || (header[0] >> 4) != 4) return 0;
    unsigned hlen = (header[0] & 15u) * 4u, total = be16(header + 2);
    if (hlen < 20 || header[9] != 17 || (be16(header + 6) & 0x3fff) || total > p->tot_len || total < hlen + 8 || total - hlen > sizeof(packet)) return 0;
    if (pbuf_copy_partial(p, header, (u16_t)hlen, 0) != hlen) return 0;
    if (pbuf_copy_partial(p, packet, (u16_t)(total - hlen), (u16_t)hlen) != total - hlen) return 0;
    unsigned port = be16(packet + 2), length = be16(packet + 4);
    if ((port != NB_NAME_PORT && port != NB_DATAGRAM_PORT) || length < 8 || length > total - hlen) return 0;
    uint32_t source, target; memcpy(&source, header + 12, 4); memcpy(&target, header + 16, 4);
    uint32_t address = ip4_addr_get_u32(netif_ip4_addr(in)), mask = ip4_addr_get_u32(netif_ip4_netmask(in));
    bool ours = target == address || target == 0xffffffffu || (address && target == (address | ~mask));
    if (!ours || !udp_checksum_ok(header, packet, length)) return 0;
    nb_udp_input(engine, source, be16(packet), (uint16_t)port, packet + 8, length - 8);
    /* With no socket on the port, the packet is consumed here: lwIP would
     * otherwise answer port-unreachable for a datagram the engine took. */
    if (bound(port)) return 0;
    pbuf_free(p); return 1;
}

/* ---- clients ---------------------------------------------------------------- */
struct work {
    struct nb_request r;
    struct file_description *owner;
    struct nb_client *client;
    volatile int done;
    int error;
};
static void completed(struct nb_request *r)
{ struct work *w = r->context; __atomic_store_n(&w->done, 1, __ATOMIC_RELEASE); cu_changed(); }
static void submit_core(void *arg)
{
    struct work *w = arg;
    if (!engine) { w->error = -ENODEV; return; }
    struct nb_client *c = w->client;
    if (w->owner) {
        for (unsigned i = 0; i < NB_CLIENTS && !c; i++) if (described[i].owner == w->owner) c = described[i].client;
        if (!c) {
            unsigned slot = NB_CLIENTS;
            for (unsigned i = 0; i < NB_CLIENTS; i++) if (!described[i].owner) { slot = i; break; }
            c = slot < NB_CLIENTS ? nb_client_open(engine) : 0;
            if (!c) { w->error = -ENFILE; return; }
            described[slot] = (struct described){w->owner, c};
        }
    }
    w->r.client = c;
    nb_submit(engine, &w->r);
}
static struct nb_request cancel_request;
static uint8_t cancel_byte;
static void cancel_done(struct nb_request *r) { (void)r; }
static void cancel_core(void *arg)
{
    /* Engine-internal NCBCANCEL of the waiter's command (same environment
     * and NCB address); it completes synchronously. */
    struct work *w = arg;
    if (!engine || w->done || !w->r.client) return;
    cancel_request = (struct nb_request){.command = NB_CANCEL, .client = w->r.client, .cancel = w->r.tag,
                                         .buffer = &cancel_byte, .complete = cancel_done};
    nb_submit(engine, &cancel_request);
}
static void close_owner_core(void *arg)
{
    struct file_description *d = arg;
    for (unsigned i = 0; i < NB_CLIENTS; i++) if (engine && described[i].owner == d) {
        nb_client_close(engine, described[i].client); described[i] = (struct described){0};
    }
}
void netbios_device_close(struct file_description *d)
{
    if (__atomic_load_n(&engine, __ATOMIC_ACQUIRE)) (void)tcpip_callback_wait(close_owner_core, d);
}
static bool data_out(unsigned command)
{
    switch (command) {
    case NB_RECV: case NB_RECVANY: case NB_DGRECV: case NB_DGRECVBC: case NB_ASTAT: case NB_SSTAT:
    case NB_FINDNAME: case NB_ENUM: case NB_RESOLVE: return true;
    default: return false;
    }
}
static bool data_in(unsigned command)
{
    switch (command) {
    case NB_SEND: case NB_SENDNA: case NB_CHAINSEND: case NB_CHAINSENDNA: case NB_DGSEND: case NB_DGSENDBC: case NB_PRELOAD: return true;
    default: return false;
    }
}
_Static_assert(sizeof(struct nb_preload) == sizeof(struct ciuki_netbios_preload) && NB_PRELOAD == CIUKI_NETBIOS_PRELOAD &&
               NB_PRELOAD_MAX == CIUKI_NETBIOS_PRELOAD_MAX &&
               __builtin_offsetof(struct nb_preload, address) == __builtin_offsetof(struct ciuki_netbios_preload, address) &&
               __builtin_offsetof(struct nb_preload, group) == __builtin_offsetof(struct ciuki_netbios_preload, group),
               "engine and ABI preload records");
static bool administrator(const struct process *p)
{
    const struct ciuki_credential *c = p && p->subject ? security_subject_credential(p->subject) : NULL;
    if (!c) return false;
    if (c->uid == CIUKI_UID_SYSTEM) return true;
    for (unsigned i = 0; i < c->group_count && i < 8; i++) if (c->groups[i] == CIUKI_GID_ADMINISTRATORS) return true;
    return false;
}
int netbios_user(struct process *p, struct file_description *d, uint32_t address, uint32_t bytes)
{
    if (bytes != sizeof(struct ciuki_netbios_ncb)) return -EINVAL;
    struct ciuki_netbios_ncb q;
    int e = copy_from_user(&q, address, sizeof(q)); if (e) return e;
    if (q.version != CIUKI_NETBIOS_VERSION || q.size != sizeof(q) || q.reserved) return -EINVAL;
    unsigned command = q.command & 0x7fu;
    bool chain = command == NB_CHAINSEND || command == NB_CHAINSENDNA;
    if (!chain) q.length2 = 0;
    if (q.length > 0xffffu || q.length2 > 0xffffu) return -EINVAL;
    /* fx-bc-net7: the shared name cache is machine state (#PRE preload). */
    if (command == NB_PRELOAD && !administrator(p)) return -EACCES;
    uint32_t capacity = q.length + q.length2;
    e = netbios_start(); if (e) return e;
    struct work *w = kzalloc(sizeof(*w)); if (!w) return -ENOMEM;
    uint8_t *buffer = op_alloc(0, capacity ? capacity : 1);
    if (!buffer) { kfree(w); return -ENOMEM; }
    /* The environment's description stays alive while its command runs. */
    d->object.retain(&d->object);
    if (data_in(command)) {
        if (q.length) e = copy_from_user(buffer, q.buffer, q.length);
        if (!e && q.length2) e = copy_from_user(buffer + q.length, q.buffer2, q.length2);
    }
    if (!e) {
        w->owner = d;
        w->r = (struct nb_request){.command = (uint8_t)command, .lana = q.lana, .lsn = q.lsn, .num = q.num, .rto = q.rto, .sto = q.sto,
                                   .buffer = buffer, .length = capacity, .tag = q.tag, .cancel = q.cancel,
                                   .complete = completed, .context = w,
                                   /* NB_PRELOAD passed the administrator check above. */
                                   .privileged = command == NB_RESOLVE || command == NB_PRELOAD};
        memcpy(w->r.callname, q.callname, 16); memcpy(w->r.name, q.name, 16);
        if (tcpip_callback_wait(submit_core, w) != ERR_OK) e = -EIO;
        else e = w->error;
    }
    struct proc_thread *thread = proc_thread_for(g_current);
    bool cancelled = false;
    while (!e) {
        unsigned seq = cu_change_snapshot();
        if (__atomic_load_n(&w->done, __ATOMIC_ACQUIRE)) break;
        /* A caught signal or a stopping process cancels the command; a
         * non-cancellable one (name registration) still runs to its end. */
        if (!cancelled && (p->state == PROC_STOPPING || (thread && proc_signal_caught(thread)))) {
            cancelled = true; (void)tcpip_callback_wait(cancel_core, w);
        }
        cu_wait_change(seq, cu_now() + 100);
    }
    if (!e) {
        q.retcode = w->r.retcode; q.lsn = w->r.out_lsn; q.num = w->r.out_num;
        memcpy(q.callname, w->r.out_callname, 16);
        if (data_out(command)) {
            uint32_t n = w->r.out_length < q.length ? w->r.out_length : q.length;
            if (n) e = copy_to_user(q.buffer, buffer, n);
            q.length = n;
        }
        if (!e) e = copy_to_user(address, &q, sizeof(q));
    }
    op_release(0, buffer, capacity ? capacity : 1); kfree(w);
    d->object.release(&d->object);
    return e;
}

/* ---- DOS VM clients (INT 5Ch) --------------------------------------------- */
static void open_core(void *arg) { struct work *w = arg; w->client = engine ? nb_client_open(engine) : 0; }
int netbios_vm_open(struct nb_client **out)
{
    int e = netbios_start(); if (e) return e;
    struct work w = {0};
    if (tcpip_callback_wait(open_core, &w) != ERR_OK || !w.client) return -ENFILE;
    *out = w.client; return 0;
}
static void vm_close_core(void *arg) { if (engine) nb_client_close(engine, arg); }
void netbios_vm_close(struct nb_client *c) { if (c && engine) (void)tcpip_callback_wait(vm_close_core, c); }
static void vm_submit_core(void *arg) { struct nb_request *r = arg; if (engine) nb_submit(engine, r); else { r->retcode = NB_IFBUSY; r->complete(r); } }
int netbios_vm_submit(struct nb_request *r)
{ return tcpip_try_callback(vm_submit_core, r) == ERR_OK ? 0 : -EAGAIN; }
