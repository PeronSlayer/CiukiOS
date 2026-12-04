/* Ciuki native sockets over the pinned sequential API. Public fds are never
 * lwIP descriptors. One worker owns normal calls; control owns teardown.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "lwip/api.h"
#include "lwip/tcpip.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/dns.h"
#include "lwip/stats.h"
#include "lwip/ip4_addr.h"
#include <ciuki/net_stack.h>
#include <ciuki/files.h>
#include <ciuki/desktop.h>
#include <ciuki/signal.h>
#include <ciuki/kernel.h>
#include <ciuki/security_device.h>
#include <ciuki/ipx.h>
#include "poll.h"
#include <ciuki/kpages.h>

#define REQUESTS 8u
struct socket_object {
    struct proc_object object;
    struct netconn *conn;
    struct pbuf *tcp_rx;
    struct netbuf *udp_rx;
    unsigned references, active, holds, watchers, generation, flags, type, rx_offset;
    unsigned receive_ms, send_ms, shut, control_shut;
    unsigned family, protocol, ipx;
    int receive_events, send_events, error, connect_result, close_result;
    uint32_t route_address;
    struct ciuki_sockaddr_in local, peer;
    struct process *origin;
    uint32_t origin_pid;
    uint32_t security_uid, security_session;
    bool pending, used, closing, control, connecting, connected, listening, eof, failed, network_down;
    /* fx-bc-nw6: TCP urgent data, BSD urgent pointer (lwIP patch 0012).
     * Offsets count stream bytes from the first data byte; rx_seq is the
     * next byte the application reads. urg_mark is the byte after the
     * urgent byte. Without SO_OOBINLINE the urgent byte leaves the stream
     * (oob_holes are skipped by normal reads) and waits in oob_byte. */
    uint32_t rx_seq, urg_mark, oob_holes[8];
    unsigned oob_hole_count;
    uint8_t oob_byte;
    bool urg_valid, urg_arrived, urg_taken, oob_have, oob_inline;
    /* fx-dplaylan round 4: traffic since this socket's last [net] socket
     * record: arrivals the stack queued, receives and sends of the owner,
     * and the last remote address it sent to or received from. */
    unsigned traffic_in, traffic_rx, traffic_tx, traffic_rx_bytes, traffic_tx_bytes;
    struct ciuki_sockaddr_in traffic_last;
    /* fx-pollherd: the poll entries of this socket (ciuki/pollwait.h), and
     * since round 2 the entries of its blocking calls (struct request) and
     * of an IPX socket too: Linux's sk_sleep(sk) queue, which serves both
     * poll() and a blocking recv/send/accept/connect. Empty whenever the
     * slot is free: an entry exists only while its call holds a watcher or
     * a request hold, and the control worker reuses no held slot. */
    struct poll_head poll;
};
static bool socket_subject(const struct process *p,const struct socket_object *s)
{
    const struct ciuki_credential *c=security_credential(p);
    return security_process_live(p) && c && c->uid==s->security_uid && c->session_id==s->security_session;
}
static struct socket_object *sockets;
int socket_buffers_reserve(void)
{
    if (!sockets) sockets=kpages_alloc(CIUKI_SOCKET_MAX*sizeof(*sockets));
    return sockets ? 0 : -ENOMEM;
}
int cu_socket_boot_ready(void) { return sockets!=NULL; }
unsigned cu_socket_boot_pages(void)
{ return (CIUKI_SOCKET_MAX*sizeof(*sockets)+4095u)/4096u; }
void cu_socket_boot_account(void)
{
#ifndef LWIP_HOST
    ledger_move(V2P(sockets),cu_socket_boot_pages(),MM_KERNEL,MM_NET);
#endif
}
static unsigned object_generation, tcp_count, udp_count, listeners;
static sys_mbox_t commands;
static bool workers_ready;
/* Protected counters, drained by the already allocated network watch message.
 * At most one summary per category per ten-second window, no new timers. */
struct tcp_record {
    unsigned count,attempts,established,failed,pid;
    uint32_t address; unsigned port; int error;
    uint64_t due;
};
static struct tcp_record tcp_records[3];
static void tcp_record(struct socket_object *s,unsigned kind,int error,unsigned state)
{
    if(s->type!=SOCK_STREAM)return;
    sys_prot_t f=sys_arch_protect();struct tcp_record *r=&tcp_records[kind];
    if(r->count!=UINT32_MAX)r->count++;
    if(!state && r->attempts!=UINT32_MAX)r->attempts++;
    if(state==1 && r->established!=UINT32_MAX)r->established++;
    if(state==2 && r->failed!=UINT32_MAX)r->failed++;
    r->pid=s->origin_pid;r->address=s->peer.address;r->port=lwip_ntohs(s->peer.port);r->error=error;
    sys_arch_unprotect(f);
}
/* fx-dplaylan round 4: per-socket traffic records. Every ten-second window
 * the network watch writes one line per socket that moved data in it, then
 * the sockets closed with unreported traffic, at most 24 lines (the rest are
 * counted in one suppressed line), and one line of the stack's UDP counters
 * when they changed (datagrams for a port nobody listens on are no_port).
 * Counters are protected fields; nothing is allocated. */
struct traffic_record {
    unsigned pid, type, family, closed, in, rx, tx, rx_bytes, tx_bytes;
    struct ciuki_sockaddr_in local, peer, last;
};
static struct traffic_record traffic_closed[16];
static unsigned traffic_closed_count, traffic_closed_lost;
static uint64_t traffic_window;
static struct stats_proto traffic_udp;
static bool traffic_moved(const struct socket_object *s)
{ return s->traffic_in || s->traffic_rx || s->traffic_tx; }
/* Under sys_arch_protect: the counters of `s` become a record and restart. */
static void traffic_take(struct socket_object *s, struct traffic_record *r, unsigned closed)
{
    *r = (struct traffic_record){ .pid = s->origin_pid, .type = s->type, .family = s->family, .closed = closed,
        .in = s->traffic_in, .rx = s->traffic_rx, .tx = s->traffic_tx, .rx_bytes = s->traffic_rx_bytes,
        .tx_bytes = s->traffic_tx_bytes, .local = s->local, .peer = s->peer, .last = s->traffic_last };
    s->traffic_in = s->traffic_rx = s->traffic_tx = s->traffic_rx_bytes = s->traffic_tx_bytes = 0;
}
/* Under sys_arch_protect, when a socket's object is retired. */
static void traffic_retire(struct socket_object *s)
{
    if (!traffic_moved(s)) return;
    if (traffic_closed_count < sizeof(traffic_closed) / sizeof(*traffic_closed))
        traffic_take(s, &traffic_closed[traffic_closed_count++], 1);
    else if (traffic_closed_lost != UINT32_MAX) traffic_closed_lost++;
}
static char *traffic_address(char *out, size_t size, unsigned family, const struct ciuki_sockaddr_in *a)
{
    if (family == AF_IPX) {
        struct ciuki_sockaddr_ipx x; memcpy(&x, a, sizeof(x));
        ksnprintf(out, size, "%02x%02x%02x%02x.%02x%02x%02x%02x%02x%02x:%04x", x.network[0], x.network[1],
                  x.network[2], x.network[3], x.node[0], x.node[1], x.node[2], x.node[3], x.node[4], x.node[5],
                  lwip_ntohs(x.socket));
    } else {
        const uint8_t *ip = (const uint8_t *)&a->address;
        ksnprintf(out, size, "%u.%u.%u.%u:%u", ip[0], ip[1], ip[2], ip[3], lwip_ntohs(a->port));
    }
    return out;
}
static void traffic_line(const struct traffic_record *r)
{
    static const char *const ip[] = { "?", "tcp", "udp", "raw", "?", "?" }, *const ipx[] = { "?", "spx", "ipx", "?", "?", "spx-seq" };
    char local[40], peer[40], last[40];
    klog("[net] socket pid=%u proto=%s local=%s peer=%s last=%s in=%u rx=%u rx_bytes=%u tx=%u tx_bytes=%u closed=%u window_ms=10000",
         r->pid, (r->family == AF_IPX ? ipx : ip)[r->type < 6 ? r->type : 0],
         traffic_address(local, sizeof(local), r->family, &r->local), traffic_address(peer, sizeof(peer), r->family, &r->peer),
         traffic_address(last, sizeof(last), r->family, &r->last), r->in, r->rx, r->rx_bytes, r->tx, r->tx_bytes, r->closed);
}
static void traffic_records(uint64_t now)
{
    sys_prot_t f = sys_arch_protect();
    bool due = now < traffic_window || now - traffic_window >= 10000;
    if (due) traffic_window = now;
    sys_arch_unprotect(f);
    if (!due) return;
    unsigned lines = 0, suppressed = 0;
    for (unsigned i = 0; sockets && i < CIUKI_SOCKET_MAX; i++) {
        struct traffic_record r; bool take;
        f = sys_arch_protect();
        take = sockets[i].used && traffic_moved(&sockets[i]);
        if (take) traffic_take(&sockets[i], &r, 0);
        sys_arch_unprotect(f);
        if (!take) continue;
        if (lines < 24) { traffic_line(&r); lines++; } else suppressed++;
    }
    for (;;) {
        struct traffic_record r; bool take;
        f = sys_arch_protect();
        take = traffic_closed_count != 0;
        if (take) {
            r = traffic_closed[0]; traffic_closed_count--;
            memmove(traffic_closed, traffic_closed + 1, traffic_closed_count * sizeof(*traffic_closed));
        } else { suppressed += traffic_closed_lost; traffic_closed_lost = 0; }
        sys_arch_unprotect(f);
        if (!take) break;
        if (lines < 24) { traffic_line(&r); lines++; } else suppressed++;
    }
    if (suppressed) klog("[net] socket suppressed=%u window_ms=10000", suppressed);
#if LWIP_STATS && UDP_STATS
    struct stats_proto u = lwip_stats.udp;
    if (u.recv != traffic_udp.recv || u.xmit != traffic_udp.xmit || u.drop != traffic_udp.drop) {
        klog("[net] udp recv=%u xmit=%u no_port=%u drop=%u window_ms=10000", (unsigned)(u.recv - traffic_udp.recv),
             (unsigned)(u.xmit - traffic_udp.xmit), (unsigned)(u.proterr - traffic_udp.proterr), (unsigned)(u.drop - traffic_udp.drop));
        traffic_udp = u;
    }
#endif
}
void ciuki_tcp_records(void)
{
    static const char *const names[]={"connect","reset","timeout"};
    uint64_t now=cu_now();
    for(unsigned i=0;i<3;i++){
        sys_prot_t f=sys_arch_protect();struct tcp_record r=tcp_records[i];
        bool emit=r.count && now>=r.due;
        if(emit){tcp_records[i]=(struct tcp_record){.due=now+10000};}
        sys_arch_unprotect(f);
        if(!emit)continue;
        const uint8_t *ip=(const uint8_t *)&r.address;
        klog("[net] tcp %s count=%u attempts=%u established=%u failed=%u last_ip=%u.%u.%u.%u port=%u errno=%d pid=%u window_ms=10000",
             names[i],r.count,r.attempts,r.established,r.failed,ip[0],ip[1],ip[2],ip[3],r.port,r.error,r.pid);
    }
    traffic_records(now);
}
enum operation { OP_NEW, OP_BIND, OP_CONNECT, OP_LISTEN, OP_ACCEPT, OP_SEND, OP_RECV, OP_NAME, OP_OPTION };
struct request {
    enum operation operation;
    struct socket_object *socket;
    struct netconn *accepted;
    struct socket_object *created;
    struct process *reserved_process;
    int reserved_fd;
    struct ciuki_sockaddr_in address;
    unsigned bytes, flags, output_flags, option, level, length, which;
    int result;
    bool used, submitted, done, abandoned, has_address;
    void (*outer_cleanup)(void *);
    void *outer_operation;
    struct proc_thread *thread;
    struct process *process;
    int fd;
    unsigned fd_generation;
    uint64_t deadline;
    int cancelled;
    bool committed;
    uint32_t urgent_up;   /* OP_SEND MSG_OOB: previous send mark */
    uint8_t urgent_flags;
    /* fx-pollherd round 2: the request's own wait, as lwIP's per-netconn
     * op_completed semaphore and lwip_select's per-call select_cb (2.2.1
     * src/api/api_lib.c, src/api/sockets.c). `table` is triggered by its
     * completion (socket_worker), by a change of what its cancellation
     * reads (net_fd_changed, net_poll_interrupt) and through `entry`, on its
     * socket's head from request_new to request_free, by the socket's
     * events that meet the entry's key (the operation's interest; 0 for an
     * operation that only waits for its completion: keyless changes only).
     * Each trigger moves `sequence`, the request's own change sequence (the
     * shared cu_change_snapshot/cu_wait_change before). */
    struct poll_table table;
    struct poll_entry entry;
    unsigned sequence;
    uint8_t buffer[CIUKI_SOCKET_IO_MAX];
    struct cu_waiter waiter;     /* initialised once (cu_sockets_init); never cleared */
};
/* The socket worker, after a request: what the owner moved. */
static void traffic_note(const struct request *r)
{
    struct socket_object *s = r->socket;
    bool datagram = s->type != SOCK_STREAM;
    if (r->result < 0 || (r->operation != OP_SEND && r->operation != OP_RECV)) return;
    if (r->operation == OP_RECV && ((r->flags & MSG_PEEK) || (!r->result && !datagram))) return;
    sys_prot_t f = sys_arch_protect();
    if (r->operation == OP_SEND) {
        s->traffic_tx++; s->traffic_tx_bytes += (unsigned)r->result;
        if (r->has_address) s->traffic_last = r->address;
    } else {
        s->traffic_rx++; s->traffic_rx_bytes += (unsigned)r->result;
        if (datagram) s->traffic_last = r->address;
    }
    sys_arch_unprotect(f);
}
/* fx-bootmap: REQUESTS records (about 257 KB with their I/O buffers) are one
 * NORMAL page run taken by cu_sockets_init and charged to MM_NET, as the
 * image's net BSS region was; never image storage in the 16 MiB boot map. */
static struct request *requests;
/* fx-pollherd (ciuki/pollwait.h, Linux v6.12 fs/select.c): the blocked
 * polls and the counters. Round 2: no class head; every descriptor's head
 * belongs to its object (readiness_head). */
static struct poll_operation *pollers;
static struct net_poll_stats poll_counters;
static uint64_t request_direct_wakes;   /* completion, fd and signal triggers (net_poll_stats) */
/* Under the short protection: the pollers and blocked calls of `s` whose
 * key meets `events` (0: all) run again. Thread context. */
static void socket_poll(struct socket_object *s, uint32_t events)
{
    poll_wake(&s->poll, events);
}
/* fx-pollherd round 2: the requests of `p` (task 0) or of `task` whose
 * cancellation reads what changed (the fd generation of `fd`, CIUKI_OPEN_MAX
 * for any, the thread's signals) re-test it: their own wait is triggered.
 * Before, cu_changed() woke every adapter wait. Under the short protection. */
static void requests_trigger(const struct process *p, const struct task *task, unsigned fd)
{
    for (unsigned i = 0; requests && i < REQUESTS; i++) {
        struct request *r = &requests[i];
        if (!r->used) continue;
        if (task ? r->thread && r->thread->task == task :
            (!p || r->process == p || r->reserved_process == p || (r->thread && r->thread->process == p)) &&
            (fd >= CIUKI_OPEN_MAX || r->fd == (int)fd || r->reserved_fd == (int)fd)) {
            request_direct_wakes++; poll_table_trigger(&r->table);
        }
    }
}
/* fx-pollherd round 2: the control worker's own wait. It closes a socket
 * whose last reference, request hold, capture and watcher are gone and
 * runs a half shutdown; each of those changes kicks it (before, the shared
 * cu_changed). Its 10 ms bound stays the safety net it was. */
static struct cu_waiter control_waiter;
static struct cu_waiter udp_close_waiter;
static bool control_kicked, control_waiter_ready;
static void control_kick(void)
{
    sys_prot_t f = sys_arch_protect();
    control_kicked = true;
    if (control_waiter_ready) cu_waiter_wake(&control_waiter);
    sys_arch_unprotect(f);
}
static bool control_ready(void *arg) { (void)arg; return control_kicked; }
#ifdef LWIP_HOST
void cu_socket_test_hook(unsigned) __attribute__((weak));
#define TEST_HOOK(n) do { if (cu_socket_test_hook) cu_socket_test_hook(n); } while (0)
#else
#define TEST_HOOK(n) ((void)0)
#endif

uint32_t net_socket_count(void)
{
    sys_prot_t f = sys_arch_protect(); unsigned n = 0;
    for (unsigned i = 0; sockets && i < CIUKI_SOCKET_MAX; i++) n += sockets[i].used;
    sys_arch_unprotect(f); return n;
}
void net_socket_snapshot(struct ciuki_net_socket_list *list)
{
    memset(list,0,sizeof(*list));list->size=sizeof(*list);list->version=1;
    const struct process *caller=proc_current();
    const struct ciuki_credential *credential=security_credential(caller);
    if (!security_process_live(caller) || !credential) return;
    bool system=security_device_system(caller), admin=security_device_admin(caller);
    sys_prot_t f=sys_arch_protect();
    for(unsigned i=0;sockets && i<CIUKI_SOCKET_MAX;i++) {
        struct socket_object *s=&sockets[i];if(!s->used || s->pending || s->closing || s->family==AF_IPX)continue;
        if (!system && (s->security_uid==CIUKI_UID_SYSTEM ||
            (!admin && (s->security_uid!=credential->uid || s->security_session!=credential->session_id)))) continue;
        if (!system && !admin) {
            bool owned=false;
            for (unsigned fd=0;fd<CIUKI_OPEN_MAX && !owned;fd++)
                owned=file_fd_object(caller,(int)fd)==&s->object;
            if (!owned) continue;
        }
        struct ciuki_net_socket_info *out=&list->sockets[list->count++];
        out->pid=s->origin_pid;out->type=s->type;
        out->state=s->listening?CIUKI_NET_SOCKET_LISTEN:s->connecting?CIUKI_NET_SOCKET_CONNECTING:
            s->connected?(s->eof?CIUKI_NET_SOCKET_CLOSE_WAIT:CIUKI_NET_SOCKET_CONNECTED):CIUKI_NET_SOCKET_CLOSED;
        out->local_address=s->local.address;out->local_port=s->local.port;
        out->peer_address=s->peer.address;out->peer_port=s->peer.port;
    }
    sys_arch_unprotect(f);
}
static void retain(struct proc_object *o)
{
    sys_prot_t f = sys_arch_protect(); ((struct socket_object *)o)->references++; sys_arch_unprotect(f);
}
static void release(struct proc_object *o)
{
    sys_prot_t f = sys_arch_protect(); struct socket_object *s = (void *)o;
    bool last = !--s->references;
    if (last) { s->closing = true; socket_poll(s, 0); }
    sys_arch_unprotect(f);
    if (last) control_kick();
}
bool net_socket_object(struct proc_object *o) { return o && o->release == release; }
struct udp_close_target { struct socket_object *socket; unsigned generation; };
static bool udp_close_done(void *arg)
{
    struct udp_close_target *t = arg;
    return t->socket->generation != t->generation || !t->socket->used || t->socket->close_result;
}
int net_socket_close_wait_udp(struct proc_object *o)
{
    sys_prot_t f = sys_arch_protect(); struct socket_object *s = (void *)o;
    bool wait = s->family == AF_INET && s->type == SOCK_DGRAM && s->references == 1;
    struct udp_close_target target = { s, s->generation };
    release(o);
    sys_arch_unprotect(f);
    if (!wait) return 0;
    /* No reference/hold is kept: the control worker needs exclusive ownership
     * to delete the netconn. The pool slot is permanent; generation detects
     * reuse before this caller wakes. No descriptor is looked up after close. */
    (void)cu_waiter_wait(&udp_close_waiter, udp_close_done, &target, UINT64_MAX);
    f = sys_arch_protect();
    int result = s->generation == target.generation && s->used ? s->close_result : 0;
    sys_arch_unprotect(f); return result ? -EIO : 0;
}
uint32_t *net_socket_flags(struct proc_object *o) { return net_socket_object(o) ? &((struct socket_object *)o)->flags : NULL; }
/* A descriptor of `p` changed (installed, closed, replaced, dup'ed over):
 * its generation moves, so a poll that captured it reports POLLNVAL. Only
 * the polls of `p` that poll `fd` scan again, and only a socket request of
 * `p` on `fd` re-tests its cancellation. fd CIUKI_OPEN_MAX: every
 * descriptor of `p`; p 0: every poll and request (no kernel caller since
 * fx-pollherd). Before, every call woke every poller of the system and
 * every adapter wait (cu_changed). */
void net_fd_changed(struct process *p, unsigned fd)
{
    sys_prot_t f = sys_arch_protect();
    if (p && fd < CIUKI_OPEN_MAX) p->fd_generation[fd]++;
    for (struct poll_operation *op = pollers; op; op = op->next) {
        if (p && (op->process != p || (fd < CIUKI_OPEN_MAX && !((op->fds[fd / 32] >> (fd % 32)) & 1u)))) continue;
        if (!op->table.triggered) poll_counters.fd_wakes++;
        poll_table_trigger(&op->table);
    }
    requests_trigger(p, 0, fd);
    sys_arch_unprotect(f);
}
/* fx-pollherd: a caught signal (`task`) or a stopping process (task 0):
 * proc_interrupt and proc_stop (proc/process.c). The polls of that task or
 * process scan again (interrupted() ends them) and an adapter wait of
 * theirs re-tests its cancellation. Called with interrupts off. */
void net_poll_interrupt(struct process *p, struct task *task)
{
    sys_prot_t f = sys_arch_protect();
    for (struct poll_operation *op = pollers; op; op = op->next) {
        if (task ? op->task != task : op->process != p) continue;
        if (!op->table.triggered) poll_counters.interrupt_wakes++;
        poll_table_trigger(&op->table);
    }
    requests_trigger(p, task, CIUKI_OPEN_MAX);
    sys_arch_unprotect(f);
}
void net_poll_stats(struct net_poll_stats *out)
{
    sys_prot_t f = sys_arch_protect();
    *out = poll_counters; out->pollers = 0;
    out->request_event_wakes = poll_counters.request_wakes - request_direct_wakes;
    for (struct poll_operation *op = pollers; op; op = op->next) out->pollers++;
    sys_arch_unprotect(f);
}
/* fx-pollherd round 2 (ciuki/pollwait.h): a device object's publication
 * (the input queue, /dev/mixer, /dev/media, /dev/session, /dev/net, a
 * directory watch). Any context, an interrupt included: Linux's
 * wake_up_poll runs wherever the producer runs (evdev_pass_values ->
 * wake_up_interruptible_poll from the input interrupt; drivers/input/
 * evdev.c v6.12). The walk visits only that object's entries and each
 * woken call costs O(1) (cu_waiter_wake_any). Round 1 deferred the walk of
 * one device class head to the device worker (a latch turn after the
 * producer's own); before fx-pollherd it was cu_changed_irq, one waiter of
 * the shared queue per device worker turn. */
void net_poll_publish(struct poll_head *head, uint32_t events)
{
    if (!head) return;
    sys_prot_t f = sys_arch_protect();
    poll_counters.published++;
    for (struct poll_entry *e = head->first; e; e = e->next)
        if (!e->table->triggered && (!events || (events & e->key))) poll_counters.published_any++;
    poll_wake_any(head, events);
    sys_arch_unprotect(f);
}
/* fx-pollherd round 2: IPX endpoint `token` (net/ipx_runtime.c) changed
 * what ipx_events reports. Its socket's head (polls and blocking calls) is
 * woken, no other: before, net_input_changed and cu_changed_irq woke the
 * device class and every adapter wait at every IPX call, tick and frame.
 * Any context. */
void net_ipx_changed(unsigned token)
{
    sys_prot_t f = sys_arch_protect();
    for (unsigned i = 0; sockets && i < CIUKI_SOCKET_MAX; i++)
        if (sockets[i].used && sockets[i].family == AF_IPX && sockets[i].ipx == token) poll_wake_any(&sockets[i].poll, 0);
    sys_arch_unprotect(f);
}
static int error_number(err_t e)
{
    switch (e) {
    case ERR_OK: return 0;
    case ERR_MEM: return -ENOBUFS;
    case ERR_BUF: return -ENOBUFS;
    case ERR_TIMEOUT: return -ETIMEDOUT;
    case ERR_RTE: return -ENETUNREACH;
    case ERR_INPROGRESS: return -EINPROGRESS;
    case ERR_VAL: case ERR_ARG: return -EINVAL;
    case ERR_WOULDBLOCK: return -EAGAIN;
    case ERR_USE: return -EADDRINUSE;
    case ERR_ALREADY: return -EALREADY;
    case ERR_ISCONN: return -EISCONN;
    case ERR_CONN: return -ENOTCONN;
    case ERR_IF: return -ENETDOWN;
    case ERR_ABRT: return -ECONNABORTED;
    case ERR_RST: return -ECONNRESET;
    case ERR_CLSD: return -EPIPE;
    default: return -ENETDOWN;
    }
}
static void notify(struct netconn *conn, enum netconn_evt evt, u16_t length)
{
    sys_prot_t f = sys_arch_protect();
    for (unsigned i = 0; sockets && i < CIUKI_SOCKET_MAX; i++) {
        struct socket_object *s = &sockets[i]; if (!s->used || s->conn != conn) continue;
        if (evt == NETCONN_EVT_RCVPLUS) { s->receive_events++; if (length) s->traffic_in++; }
        if (evt == NETCONN_EVT_RCVMINUS) s->receive_events--;
        if (evt == NETCONN_EVT_SENDPLUS) { s->send_events = 1; if (s->connecting) { s->connecting = false; s->connected = true; s->connect_result = 0; tcp_record(s,0,0,1); } }
        if (evt == NETCONN_EVT_SENDMINUS) s->send_events = 0;
        if (evt == NETCONN_EVT_ERROR) {
            int e = error_number(conn->pending_err);
            /* SYN refused is RST before a connection has been established. */
            if (s->connecting && e == -ECONNRESET) e = -ECONNREFUSED;
            /* tcp_slowtmr reports SYN/data retry and keepalive exhaustion as
             * ERR_ABRT. Our
             * adapter's local teardown is marked control/closing/down. */
            if((s->connecting || s->connected) && e==-ECONNABORTED && !s->control && !s->closing && !s->network_down)e=-ETIMEDOUT;
            if (e) {
                if(s->connecting)tcp_record(s,0,-e,2);
                if(conn->pending_err==ERR_RST)tcp_record(s,1,-e,2);
                if(e==-ETIMEDOUT)tcp_record(s,2,-e,2);
                s->error = -e; s->failed = true;
                if (s->connecting) s->connect_result = e;
            } else {
                /* api_msg also announces successful full shutdown as ERROR. */
                s->eof = true; s->shut |= 3;
            }
            s->connecting = false;
        }
        /* fx-pollherd: lwIP 2.2.1 event_callback (src/api/sockets.c) checks
         * its select waiters for RCVPLUS, SENDPLUS and ERROR only, and
         * lwip_poll_should_wake matches POLLIN to a receive event, POLLOUT
         * to a send event and wakes on an error whatever was asked. The
         * same here, with the socket's own head and Linux's key filter. */
        if (evt == NETCONN_EVT_RCVPLUS) socket_poll(s, POLLIN);
        if (evt == NETCONN_EVT_SENDPLUS) socket_poll(s, POLLOUT);
        if (evt == NETCONN_EVT_ERROR) socket_poll(s, 0);
        break;
    }
    /* Accepted PCBs may notify before netconn_accept returns. Readiness is
     * reconstructed from the child's receive mailbox at installation.
     * fx-pollherd round 2: the socket's head above also wakes its blocking
     * calls; nothing else waits for a netconn event (no cu_changed). */
    sys_arch_unprotect(f);
}
static void reclaim_request(struct request *r)
{
    poll_entry_remove(&r->entry);       /* fx-pollherd round 2: off its socket's head */
    if (r->created) {
        r->created->pending = false;
        if (r->created != r->socket) r->created->holds--;
        release(&r->created->object);
    }
    if (r->reserved_process) file_fd_cancel(r->reserved_process, r->reserved_fd);
    if (r->socket) r->socket->holds--;
    r->used = false;
}
static void abandon(void *arg)
{
    struct request *r = arg;
    void (*outer)(void *) = r->outer_cleanup; void *outer_arg = r->outer_operation;
    sys_prot_t f = sys_arch_protect();
    if (r->reserved_process) { file_fd_cancel(r->reserved_process, r->reserved_fd); r->reserved_process = NULL; }
    r->abandoned = true;
    poll_entry_remove(&r->entry);
    if (!r->submitted || r->done) reclaim_request(r);
    sys_arch_unprotect(f);
    if (outer) outer(outer_arg);
    control_kick();
}
/* fx-pollherd round 2: a request's own wait (struct request). Every
 * trigger moves the sequence and is delivered (the table re-arms at once:
 * one thread waits, and a snapshot taken before submit must see a change
 * made during it, as with the shared sequence before). */
static void request_table_wake(struct poll_table *t, bool any_context)
{
    struct request *r = t->owner;
    t->triggered = false;
    r->sequence++;
    poll_counters.request_wakes++;
    if (any_context) cu_waiter_wake_any(&r->waiter); else cu_waiter_wake(&r->waiter);
}
struct request_wait { const struct request *request; unsigned sequence; };
static bool request_ready(void *arg)
{
    const struct request_wait *w = arg;
    return w->request->sequence != w->sequence;
}
/* cu_change_snapshot of this request: taken before testing what it waits for. */
static unsigned request_snapshot(struct request *r)
{
    sys_prot_t f = sys_arch_protect(); unsigned n = r->sequence; sys_arch_unprotect(f); return n;
}
/* cu_wait_change: until a trigger after `sequence` or the deadline. */
static void request_sleep(struct request *r, unsigned sequence, uint64_t deadline)
{
    struct request_wait w = { r, sequence };
    sys_prot_t f = sys_arch_protect(); poll_counters.request_sleeps++; sys_arch_unprotect(f);
    cu_waiter_wait(&r->waiter, request_ready, &w, deadline);
}
/* The socket events a blocking call waits for (the entry's key). */
static void request_interest(struct request *r, uint32_t key)
{
    sys_prot_t f = sys_arch_protect(); r->entry.key = key; sys_arch_unprotect(f);
}
static struct request *request_new(struct socket_object *s)
{
    sys_prot_t f = sys_arch_protect(); struct request *r = NULL;
    for (unsigned i = 0; requests && i < REQUESTS; i++) if (!requests[i].used) {
        r = &requests[i]; memset(r, 0, __builtin_offsetof(struct request, buffer));
        r->used = true; r->socket = s; if (s) s->holds++;
        /* fx-pollherd round 2: the request's table, and its entry on the
         * socket's head (key 0: only keyless changes until a wait sets it). */
        poll_table_setup(&r->table, request_table_wake, r);
        if (s) poll_entry_add(&r->table, &r->entry, &s->poll, 0);
        r->deadline = UINT64_MAX;
        r->thread = proc_thread_for(g_current);
        r->outer_cleanup = r->thread ? r->thread->cleanup : NULL;
        r->outer_operation = r->thread ? r->thread->operation : NULL;
        if (r->thread) { r->thread->cleanup = abandon; r->thread->operation = r; }
        break;
    }
    sys_arch_unprotect(f); return r;
}
static void request_free(struct request *r)
{
    sys_prot_t f = sys_arch_protect();
    if (r->thread) { r->thread->cleanup = r->outer_cleanup; r->thread->operation = r->outer_operation; }
    reclaim_request(r); sys_arch_unprotect(f); control_kick();
}
static bool interrupted(struct process *p)
{
    struct proc_thread *t = proc_thread_for(g_current);
    return p->state == PROC_STOPPING || (t && proc_signal_caught(t));
}
static struct socket_object *lookup(struct process *p, int fd, int *error)
{
    struct proc_object *o = file_fd_object(p, fd);
    *error = !o ? -EBADF : !net_socket_object(o) ? -ENOTSOCK : 0;
    if (!*error && !socket_subject(p,(void *)o)) *error=-EACCES;
    return *error ? NULL : (void *)o;
}
static bool still_open(struct process *p, int fd, unsigned generation, struct socket_object *s)
{
    return socket_subject(p,s) && p->state != PROC_STOPPING && p->fd_generation[fd] == generation &&
           file_fd_object(p, fd) == &s->object && !s->closing;
}
int net_socket_capture(struct process *p, int fd, struct net_socket_ref *ref)
{
    sys_prot_t f = sys_arch_protect(); int e;
    struct socket_object *s = lookup(p, fd, &e);
    if (s) { s->holds++; ref->object = &s->object; ref->generation = p->fd_generation[fd]; }
    sys_arch_unprotect(f); return e;
}
void net_socket_drop(struct net_socket_ref *ref)
{
    sys_prot_t f = sys_arch_protect();
    if (ref->object) { ((struct socket_object *)ref->object)->holds--; ref->object = NULL; }
    sys_arch_unprotect(f); control_kick();
}
static struct socket_object *lookup_captured(struct process *p, int fd, int *error,
                                            const struct net_socket_ref *ref)
{
    if (!ref) return lookup(p, fd, error);
    struct socket_object *s = (void *)ref->object;
    *error = !s || !still_open(p, fd, ref->generation, s) ? -EBADF : 0;
    return *error ? NULL : s;
}
/* Called under the port's short protection, including by the worker, using
 * the submitting thread rather than the worker's current task. Preparation
 * may include internal getaddr/core waits; it is not a consuming commit. */
static int cancellation(struct request *r)
{
    if (r->abandoned) return -EINTR;
    if (r->process && !still_open(r->process, r->fd, r->fd_generation, r->socket)) return -EBADF;
    bool interruptible = r->operation == OP_CONNECT || r->operation == OP_ACCEPT ||
                         r->operation == OP_SEND || r->operation == OP_RECV;
    if (interruptible && r->thread && proc_signal_caught(r->thread)) return -EINTR;
    if (cu_now() >= r->deadline) return r->operation == OP_CONNECT ? -ETIMEDOUT : -EAGAIN;
    return 0;
}
static int commit(struct request *r)
{
    sys_prot_t f = sys_arch_protect();
    int e = r->committed ? 0 : r->cancelled ? r->cancelled : cancellation(r);
    if (!e) r->committed = true;
    sys_arch_unprotect(f); return e;
}
static void address_out(struct ciuki_sockaddr_in *out, const ip_addr_t *ip, u16_t port)
{
    *out = (struct ciuki_sockaddr_in){ .family = AF_INET, .port = lwip_htons(port), .address = ip4_addr_get_u32(ip_2_ip4(ip)) };
}
static int address_check(const struct ciuki_sockaddr_in *a, bool unspec)
{
    for (unsigned i = 0; i < 8; i++) if (a->zero[i]) return -EINVAL;
    if (a->family == AF_UNSPEC && unspec && !a->address && !a->port) return 0;
    if (a->family != AF_INET) return -EAFNOSUPPORT;
    uint32_t host = lwip_ntohl(a->address);
    if ((host & 0xf0000000u) == 0xe0000000u) return -EAFNOSUPPORT;
    return 0;
}
static void free_rx(struct socket_object *s)
{
    if (s->tcp_rx) pbuf_free(s->tcp_rx);
    if (s->udp_rx) netbuf_delete(s->udp_rx);
    s->tcp_rx = NULL; s->udp_rx = NULL; s->rx_offset = 0;
}
/* fx-bc-nw6: TCP urgent data. Caller holds sys_arch_protect. */
static void urgent_note(struct socket_object *s, const struct tcp_pcb *pcb)
{
    if (!(pcb->urg_flags & TCP_URG_RCV)) return;
    uint32_t mark = pcb->rcv_up - pcb->rcv_irs - 1, arrived = pcb->rcv_nxt - pcb->rcv_irs - 1;
    if ((int32_t)(mark - s->rx_seq) <= 0) return; /* already read past it */
    if (!s->urg_valid || mark != s->urg_mark) {
        /* A newer mark replaces a queued OOB byte (BSD, Winsock "OOB data
         * in TCP"); the older urgent byte never returns to the stream. */
        if (s->urg_valid && !s->urg_taken && !s->oob_inline && s->oob_hole_count < 8 &&
            (int32_t)(s->urg_mark - 1 - s->rx_seq) >= 0) s->oob_holes[s->oob_hole_count++] = s->urg_mark - 1;
        s->urg_mark = mark; s->urg_valid = true; s->urg_taken = false;
    }
    s->urg_arrived = (int32_t)(arrived - mark) >= 0;
}
void ciuki_tcp_urgent(struct tcp_pcb *pcb)
{
    struct netconn *c = pcb->callback_arg; if (!c) return;
    sys_prot_t f = sys_arch_protect();
    for (unsigned i = 0; sockets && i < CIUKI_SOCKET_MAX; i++)
        if (sockets[i].used && sockets[i].conn == c && sockets[i].type == SOCK_STREAM) {
            urgent_note(&sockets[i], pcb); socket_poll(&sockets[i], POLLPRI | POLLIN); break;
        }
    sys_arch_unprotect(f);
}
/* An accepted connection may have announced urgent data before its socket
 * object existed. */
static void urgent_refresh_core(void *arg)
{
    struct socket_object *s = arg; struct tcp_pcb *pcb = s->conn ? s->conn->pcb.tcp : NULL;
    if (!pcb) return;
    sys_prot_t f = sys_arch_protect(); urgent_note(s, pcb); sys_arch_unprotect(f);
}
/* Unread OOB data that select's exceptfds, POLLPRI and SIOCATMARK report.
 * With SO_OOBINLINE urgent data is stream data: none waits out of band. */
static bool urgent_pending(const struct socket_object *s)
{
    if (s->oob_inline) return false;
    return s->oob_have || (s->urg_valid && s->urg_arrived && !s->urg_taken);
}
/* Distance from pos to the next byte a normal read must stop at; kind 0
 * none, 1 hole to skip, 2 inline urgent byte, 3 urgent byte to extract. */
static unsigned urgent_stop(const struct socket_object *s, uint32_t pos, uint32_t *distance)
{
    unsigned kind = 0; uint32_t best = 0;
    for (unsigned i = 0; i < s->oob_hole_count; i++) {
        uint32_t d = s->oob_holes[i] - pos;
        if ((int32_t)d >= 0 && (!kind || d < best)) { kind = 1; best = d; }
    }
    if (s->urg_valid && !s->urg_taken) {
        uint32_t d = s->urg_mark - 1 - pos;
        if ((int32_t)d >= 0 && (!kind || d < best)) { kind = s->oob_inline ? 2 : 3; best = d; }
    }
    *distance = best; return kind;
}
static void urgent_hole_drop(struct socket_object *s, uint32_t pos)
{
    for (unsigned i = 0; i < s->oob_hole_count; i++)
        if (s->oob_holes[i] == pos) { s->oob_holes[i] = s->oob_holes[--s->oob_hole_count]; return; }
}
static void urgent_send_core(void *arg)
{
    struct request *r = arg; struct tcp_pcb *pcb = r->socket->conn ? r->socket->conn->pcb.tcp : NULL;
    if (!pcb || r->socket->listening) { r->result = -ENOTCONN; return; }
    if (r->which == 0) {
        r->urgent_up = pcb->snd_up; r->urgent_flags = pcb->urg_flags;
        pcb->snd_up = pcb->snd_lbb + r->bytes; pcb->urg_flags |= TCP_URG_SND;
    } else if (r->which == 1) pcb->snd_up = pcb->snd_lbb; /* after the last byte written */
    else { pcb->snd_up = r->urgent_up; pcb->urg_flags = r->urgent_flags; }
    r->result = 0;
}
/* recv(MSG_OOB) without SO_OOBINLINE: the queued byte, else the urgent byte
 * taken from the receive queue (queued pbufs move into tcp_rx). */
static int receive_oob(struct socket_object *s, struct request *r)
{
    bool peek = (r->flags & MSG_PEEK) != 0;
    if (!r->bytes) return 0;
    sys_prot_t f = sys_arch_protect();
    if (s->oob_inline) { sys_arch_unprotect(f); return -EINVAL; }
    if (s->oob_have) {
        r->buffer[0] = s->oob_byte; if (!peek) s->oob_have = false;
        sys_arch_unprotect(f); return 1;
    }
    bool want = s->urg_valid && !s->urg_taken, arrived = s->urg_arrived;
    uint32_t target = s->urg_mark - 1, distance = target - s->rx_seq;
    sys_arch_unprotect(f);
    if (!want || (int32_t)distance < 0) return -EINVAL;
    if (!arrived) return -EAGAIN;
    for (;;) {
        unsigned have = s->tcp_rx ? s->tcp_rx->tot_len - s->rx_offset : 0;
        if (distance < have) break;
        struct pbuf *p = NULL;
        err_t e = netconn_recv_tcp_pbuf_flags(s->conn, &p, NETCONN_DONTBLOCK | NETCONN_NOAUTORCVD | NETCONN_NOFIN);
        if (e || !p) return e && e != ERR_WOULDBLOCK ? error_number(e) : -EAGAIN;
        if (!s->tcp_rx) { s->tcp_rx = p; s->rx_offset = 0; continue; }
        if (s->rx_offset) { s->tcp_rx = pbuf_free_header(s->tcp_rx, (u16_t)s->rx_offset); s->rx_offset = 0; }
        if (!s->tcp_rx) { s->tcp_rx = p; continue; }
        if ((unsigned)s->tcp_rx->tot_len + p->tot_len > 0xffffu) { pbuf_free(p); return -ENOBUFS; }
        pbuf_cat(s->tcp_rx, p);
    }
    uint8_t byte = 0;
    if (pbuf_copy_partial(s->tcp_rx, &byte, 1, (u16_t)(s->rx_offset + distance)) != 1) return -EAGAIN;
    f = sys_arch_protect();
    int result = 1;
    if (!s->urg_valid || s->urg_taken || s->urg_mark - 1 != target) result = -EAGAIN; /* replaced meanwhile */
    else if (s->oob_hole_count == 8) result = -ENOBUFS;
    else {
        s->oob_holes[s->oob_hole_count++] = target; s->urg_taken = true;
        s->oob_byte = byte; s->oob_have = peek;
    }
    sys_arch_unprotect(f);
    if (result == 1) r->buffer[0] = byte;
    return result;
}
/* Core PCB options must be changed on tcpip_thread, even though the sequential
 * adapter itself has a single owner. No raw PCB access by a native caller. */
static void option_core(void *arg)
{
    struct request *r = arg; struct socket_object *s = r->socket;
    int32_t value = 0; memcpy(&value, r->buffer, sizeof(value));
    struct ip_pcb *pcb = s->conn->pcb.ip;
    if (!pcb) { r->result = -ENOPROTOOPT; return; }
    if (r->level == SOL_SOCKET && r->option == SO_TX_BYTES) {
        value=s->type==SOCK_STREAM && !s->listening ? TCP_SND_BUF-tcp_sndbuf(s->conn->pcb.tcp) : 0;
    } else if (r->level == SOL_SOCKET && r->option == SO_RCVBUF) {
        if(r->which && s->type!=SOCK_STREAM)netconn_set_recvbufsize(s->conn,value);
        value=s->type==SOCK_STREAM?TCP_WND:netconn_get_recvbufsize(s->conn);
    } else if (r->level == IPPROTO_TCP) {
        /* Listening PCBs use the smaller tcp_pcb_listen allocation. */
        if (s->listening) { r->result = -ENOPROTOOPT; return; }
        if (r->which) { if (value) tcp_nagle_disable(s->conn->pcb.tcp); else tcp_nagle_enable(s->conn->pcb.tcp); }
        value = tcp_nagle_disabled(s->conn->pcb.tcp) ? 1 : 0;
    } else if (r->level == IPPROTO_IP) {
        if (r->which) pcb->ttl = (u8_t)value;
        value = pcb->ttl;
    } else {
        unsigned bit = r->option == SO_REUSEADDR ? SOF_REUSEADDR : r->option==SO_KEEPALIVE?SOF_KEEPALIVE:SOF_BROADCAST;
        if (r->which) { if (value) ip_set_option(pcb, bit); else ip_reset_option(pcb, bit); }
        value = ip_get_option(pcb, bit) ? 1 : 0;
    }
    memcpy(r->buffer, &value, sizeof(value));
}
static int option(struct request *r)
{
    struct socket_object *s = r->socket; int32_t value = 0;
    if(r->level==SOL_SOCKET && r->option==SO_LINGER) {
        if(s->type!=SOCK_STREAM)return -ENOPROTOOPT;
        struct ciuki_socket_linger linger={0};
        if(r->which) {
            if(r->length!=sizeof(linger))return -EINVAL;
            memcpy(&linger,r->buffer,sizeof(linger));
            if(linger.on>1 || linger.seconds>30)return -EINVAL;
            s->conn->linger=linger.on?(s16_t)linger.seconds:-1;
        } else {
            if(r->length<sizeof(linger))return -EINVAL;
            linger.on=s->conn->linger>=0;linger.seconds=linger.on?(unsigned)s->conn->linger:0;
            memcpy(r->buffer,&linger,sizeof(linger));
        }
        r->length=sizeof(linger);return 0;
    }
    if(r->level==SOL_SOCKET && r->option==SO_SNDBUF) {
        if(r->length<4)return -EINVAL;
        if(r->which) { memcpy(&value,r->buffer,4);if(value<=0)return -EINVAL; }
        /* Fixed transport allocation, never promise the caller's requested
         * size while retaining a different effective budget. */
        value=s->type==SOCK_STREAM?TCP_SND_BUF:CIUKI_UDP_MAX;
        memcpy(r->buffer,&value,4);r->length=4;return 0;
    }
    if(r->level==SOL_SOCKET && (r->option==SO_RCVBUF || r->option==SO_TX_BYTES)) {
        if(r->length<4 || (r->option==SO_TX_BYTES && r->which))return -EINVAL;
        if(r->which) {
            memcpy(&value,r->buffer,4);if(value<=0)return -EINVAL;
            if(value>DEFAULT_UDP_RECVMBOX_SIZE*CIUKI_UDP_MAX)value=DEFAULT_UDP_RECVMBOX_SIZE*CIUKI_UDP_MAX;
            memcpy(r->buffer,&value,4);
        }
        r->result=0;err_t e=tcpip_callback_wait(option_core,r);
        r->length=4;return e?error_number(e):r->result;
    }
    if (r->level == SOL_SOCKET && (r->option == SO_OOBINLINE || r->option == SO_OOB_PENDING)) {
        /* fx-bc-nw6: only TCP urgent data has a position in the stream. */
        if (s->type != SOCK_STREAM || s->listening) return -ENOPROTOOPT;
        if (r->which && r->option == SO_OOB_PENDING) return -ENOPROTOOPT;
        if (r->which) {
            if (r->length != 4) return -EINVAL;
            memcpy(&value, r->buffer, 4); if (value != 0 && value != 1) return -EINVAL;
        } else if (r->length < 4) return -EINVAL;
        sys_prot_t f = sys_arch_protect();
        if (r->which) s->oob_inline = value != 0;
        value = r->option == SO_OOBINLINE ? s->oob_inline : urgent_pending(s);
        sys_arch_unprotect(f);
        memcpy(r->buffer, &value, 4); r->length = 4; return 0;
    }
    if (r->level == SOL_SOCKET && r->option == SO_RX_BYTES) {
        if(r->which)return -ENOPROTOOPT;
        unsigned available=0;
        if(s->type==SOCK_STREAM) {
            sys_prot_t f=sys_arch_protect();
            available=s->conn->recv_avail>0?(unsigned)s->conn->recv_avail:0;
            sys_arch_unprotect(f);
            if(s->tcp_rx)available+=s->tcp_rx->tot_len-s->rx_offset;
            /* FIONREAD never counts an urgent byte taken out of the stream. */
            f=sys_arch_protect();
            unsigned out=s->oob_inline ? 0 : s->oob_hole_count+(s->urg_valid && s->urg_arrived && !s->urg_taken);
            sys_arch_unprotect(f);
            available=available>out?available-out:0;
        } else {
            if(!s->udp_rx) {
                err_t e=netconn_recv_udp_raw_netbuf_flags(s->conn,&s->udp_rx,NETCONN_DONTBLOCK);
                if(e && e!=ERR_WOULDBLOCK)return error_number(e);
            }
            if(s->udp_rx)available=s->udp_rx->p->tot_len;
        }
        memcpy(r->buffer,&available,4);r->length=4;return 0;
    }
    if (r->level == SOL_SOCKET && (r->option == SO_TYPE || r->option == SO_ERROR)) {
        if (r->which) return -ENOPROTOOPT;
        sys_prot_t f = sys_arch_protect();
        value = r->option == SO_TYPE ? (int)s->type : s->error;
        if (r->option == SO_ERROR) s->error = 0;
        sys_arch_unprotect(f);
        memcpy(r->buffer, &value, 4); r->length = 4; return 0;
    }
    if (r->level == SOL_SOCKET && (r->option == SO_RCVTIMEO || r->option == SO_SNDTIMEO)) {
        unsigned *ms = r->option == SO_RCVTIMEO ? &s->receive_ms : &s->send_ms;
        struct ciuki_socket_timeval t = { .seconds = *ms / 1000, .microseconds = (int)(*ms % 1000) * 1000 };
        if (r->which) {
            if (r->length != sizeof(t)) return -EINVAL;
            memcpy(&t, r->buffer, sizeof(t));
            if (t.seconds < 0 || t.seconds > INT32_MAX / 1000 || t.microseconds < 0 || t.microseconds >= 1000000 || t.zero) return -EINVAL;
            uint64_t total = (uint64_t)t.seconds * 1000 + ((unsigned)t.microseconds + 999) / 1000;
            if (total > INT32_MAX) return -EINVAL;
            *ms = (unsigned)total;
        } else memcpy(r->buffer, &t, sizeof(t));
        r->length = sizeof(t); return 0;
    }
    if (!((r->level == SOL_SOCKET && (r->option == SO_REUSEADDR || r->option == SO_BROADCAST ||
          (r->option==SO_KEEPALIVE && s->type==SOCK_STREAM && !s->listening))) ||
          (r->level == IPPROTO_TCP && r->option == TCP_NODELAY && s->type == SOCK_STREAM) ||
          (r->level == IPPROTO_IP && r->option == IP_TTL))) return -ENOPROTOOPT;
    if (r->which) {
        if (r->length != 4) return -EINVAL;
        memcpy(&value, r->buffer, 4); if (r->level == IPPROTO_IP ? value < 1 || value > 255 : value != 0 && value != 1) return -EINVAL;
    }
    r->result = 0;
    err_t e = tcpip_callback_wait(option_core, r);
    r->length = 4; return e ? error_number(e) : r->result;
}
static void local_address_core(void *arg)
{
    struct request *r = arg;
    uint32_t address = r->address.address;
    if (!address || (lwip_ntohl(address) >> 24) == 127) { r->result = 0; return; }
    r->result = -EADDRNOTAVAIL;
    for (struct netif *n = netif_list; n; n = n->next)
        if (netif_is_up(n) && netif_is_link_up(n) && ip4_addr_get_u32(netif_ip4_addr(n)) == address) r->result = 0;
}
static void route_address_core(void *arg)
{
    struct request *r = arg; struct socket_object *s = r->socket;
    ip4_addr_t remote = { r->has_address || r->operation == OP_CONNECT ? r->address.address : s->peer.address };
    struct netif *n = ip4_route(&remote);
    sys_prot_t f = sys_arch_protect();
    if (n) s->route_address = ip4_addr_get_u32(netif_ip4_addr(n));
    sys_arch_unprotect(f);
}
/* IPX keeps the existing request/fd ownership boundary. The protocol hub is
 * serialized with DOS ingress by its port gate, independently of lwIP PCBs. */
static void ipx_sync(struct socket_object *s)
{
    if(!s->ipx)return;
    struct ciuki_sockaddr_ipx local,peer; unsigned error=0;
    if(!net_ipx_names(s->ipx,&local,&peer)) { memcpy(&s->local,&local,16); memcpy(&s->peer,&peer,16); }
    int state=net_ipx_call(s->ipx,IPX_CALL_STATUS,NULL,0,0,NULL,&error);
    if(state<0)return;
    if(s->type!=SOCK_DGRAM) {
        s->connecting=state==SPX_CONNECTING; s->connected=state==SPX_ESTABLISHED || state==SPX_END;
        if(s->connected)s->connect_result=0;
        if(error) { s->error=(int)error; s->failed=true; s->connect_result=-(int)error; }
    }
}
static int attempt_ipx_once(struct request *r)
{
    struct socket_object *s=r->socket; struct ciuki_sockaddr_ipx a;
    memcpy(&a,&r->address,sizeof(a));
    int e=0;
    if(r->operation!=OP_RECV && r->operation!=OP_NAME && r->operation!=OP_OPTION) {
        e=commit(r); if(e)return e;
    }
    switch(r->operation) {
    case OP_NEW:
        e=net_ipx_open(s->type,s->protocol); if(e>0) { s->ipx=(unsigned)e; e=0; } break;
    case OP_BIND:e=net_ipx_call(s->ipx,IPX_CALL_BIND,NULL,0,0,&a,NULL);break;
    case OP_CONNECT:
        e=net_ipx_call(s->ipx,IPX_CALL_CONNECT,NULL,0,0,&a,NULL);
        if(e==-EINPROGRESS) { s->connecting=true;s->connected=false;s->connect_result=e; }
        else if(!e) { s->connecting=false;s->connected=a.family!=AF_UNSPEC;s->connect_result=0; }
        break;
    case OP_LISTEN:
        e=net_ipx_call(s->ipx,IPX_CALL_LISTEN,NULL,r->which,0,NULL,NULL);
        if(!e)s->listening=true;
        break;
    case OP_ACCEPT: {
        struct ciuki_sockaddr_ipx local,peer;
        e=net_ipx_call(s->ipx,IPX_CALL_ACCEPT,&local,sizeof(local),0,&peer,NULL);
        if(e>0) {
            struct socket_object *c=r->created; c->family=AF_IPX; c->protocol=NSPROTO_SPX;
            c->ipx=(unsigned)e; c->connected=true;
            memcpy(&c->local,&local,16);memcpy(&c->peer,&peer,16);r->address=c->peer;e=0;
        }
        break;
    }
    case OP_SEND:e=net_ipx_call(s->ipx,IPX_CALL_SEND,r->buffer,r->bytes,r->flags,r->has_address?&a:NULL,NULL);break;
    case OP_RECV:
        if((e=commit(r)))break;
        e=net_ipx_call(s->ipx,IPX_CALL_RECV,r->buffer,r->bytes,r->flags,&a,&r->output_flags);
        if(e>=0)memcpy(&r->address,&a,16);
        break;
    case OP_OPTION:
        if(r->level==SOL_SOCKET && (r->option==SO_RCVTIMEO || r->option==SO_SNDTIMEO))e=option(r);
        else e=net_ipx_option(s->ipx,r->which,(int)r->level,r->option,r->buffer,&r->length);
        break;
    case OP_NAME: {
        struct ciuki_sockaddr_ipx local,peer;unsigned error=0;
        int state=net_ipx_call(s->ipx,IPX_CALL_STATUS,NULL,0,0,NULL,&error);
        if(state<0) { e=state;break; }
        e=net_ipx_names(s->ipx,&local,&peer);if(e)break;
        if(r->which && (s->type==SOCK_DGRAM ? !s->connected : state!=SPX_ESTABLISHED && state!=SPX_END)) { e=-ENOTCONN;break; }
        memcpy(&r->address,r->which?&peer:&local,16);break;
    }
    }
    ipx_sync(s); return e;
}
static int attempt_ipx(struct request *r)
{
    for(;;) {
        int e=attempt_ipx_once(r);if(e!=IPX_PORT_BUSY)return e;
        /* Contention precedes every protocol side effect. Re-open cancellation
         * before yielding; data/window EAGAIN retains its ordinary meaning. */
        sys_prot_t f=sys_arch_protect();r->committed=false;
        e=cancellation(r);sys_arch_unprotect(f);if(e)return e;
        /* fx-sessionr2 (audit of the fx-shutdownfix class): the port holder
         * can be a P_NORMAL DOS VM worker; a requeue at this P_DEVICE level
         * let it run only on the 100 ms starvation dispatch or after a
         * device demotion. A busy port sleeps a tick instead. */
        cu_sleep(1);
    }
}
void net_nbt_session_yield(void) __attribute__((weak));
static int attempt(struct request *r)
{
    struct socket_object *s = r->socket; struct netconn *c = s->conn;
    ip_addr_t ip; ip_addr_set_ip4_u32(&ip, r->address.address);
    u16_t port = lwip_ntohs(r->address.port); err_t e; int cancelled;
    if (s->control || s->closing) return -EBADF;
    if (r->process && !still_open(r->process, r->fd, r->fd_generation, s)) return -EBADF;
    if (s->network_down && (r->operation == OP_SEND || r->operation == OP_RECV ||
                            r->operation == OP_CONNECT || r->operation == OP_ACCEPT)) return -ENETDOWN;
    if(s->family==AF_IPX)return attempt_ipx(r);
    switch (r->operation) {
    case OP_NEW:
        if ((cancelled = commit(r))) return cancelled;
        s->conn = netconn_new_with_proto_and_callback(s->type == SOCK_STREAM ? NETCONN_TCP :
            s->type == SOCK_RAW ? NETCONN_RAW : NETCONN_UDP, s->type == SOCK_RAW ? IPPROTO_ICMP : 0, notify);
        if (!s->conn) return -ENOBUFS;
        netconn_set_recvbufsize(s->conn,s->type==SOCK_STREAM?TCP_WND:DEFAULT_UDP_RECVMBOX_SIZE*CIUKI_UDP_MAX);
        netconn_set_nonblocking(s->conn, 1); s->send_events = s->type != SOCK_STREAM;
        return 0;
    case OP_BIND:
        r->result = 0;
        /* fx-bc-nw3: the kernel NetBIOS engine listens on TCP 139 only
         * while no socket wants it; the sharing server then retargets
         * other called names to the engine (RFC 1002 4.3.5). */
        if (s->type == SOCK_STREAM && port == 139 && net_nbt_session_yield) net_nbt_session_yield();
        e = tcpip_callback_wait(local_address_core, r);
        if (e) return error_number(e);
        if (r->result) return r->result;
        if ((cancelled = commit(r))) return cancelled;
        return error_number(netconn_bind(c, &ip, port));
    case OP_CONNECT:
        if (s->type == SOCK_DGRAM && r->address.family == AF_UNSPEC) {
            if ((cancelled = commit(r))) return cancelled;
            s->connected = false; return error_number(netconn_disconnect(c));
        }
        if (s->connecting) return -EALREADY;
        if (s->connected && s->type == SOCK_STREAM) return -EISCONN;
        e = tcpip_callback_wait(route_address_core, r); if (e) return error_number(e);
        if ((cancelled = commit(r))) return cancelled;
        s->peer = r->address;
        tcp_record(s,0,0,0);
        s->connecting = s->type == SOCK_STREAM; s->failed = false; s->connect_result = -EINPROGRESS;
        e = netconn_connect(c, &ip, port);
        if (e == ERR_OK) { s->connected = true; s->connecting = false; s->connect_result = 0; tcp_record(s,0,0,1); }
        else if (e != ERR_INPROGRESS) { s->connecting = false; s->connect_result = error_number(e); tcp_record(s,0,-s->connect_result,2); }
        return error_number(e);
    case OP_LISTEN:
        if (s->type != SOCK_STREAM) return -EOPNOTSUPP;
        if (!s->listening && listeners == 8) return -ENOBUFS;
        /* SO_REUSEADDR must never permit duplicate live listeners. The
         * normal worker owns all sequential queries in this comparison. */
        if (!s->listening) {
            ip_addr_t local; u16_t local_port;
            if (netconn_getaddr(c, &local, &local_port, 1) == ERR_OK && local_port) {
                for (unsigned i = 0; sockets && i < CIUKI_SOCKET_MAX; i++) {
                    struct socket_object *other = &sockets[i];
                    if (!other->used || !other->listening || other->closing) continue;
                    uint32_t other_ip = other->local.address;
                    if (local_port == lwip_ntohs(other->local.port) && (ip_addr_isany(&local) ||
                        !other_ip || ip4_addr_get_u32(ip_2_ip4(&local)) == other_ip)) return -EADDRINUSE;
                }
            }
        }
        if ((cancelled = commit(r))) return cancelled;
        e = netconn_listen_with_backlog(c, (u8_t)r->which);
        if (!e && !s->listening) {
            s->listening = true; listeners++;
            if (netconn_getaddr(c, &ip, &port, 1) == ERR_OK) address_out(&s->local, &ip, port);
        }
        return error_number(e);
    case OP_ACCEPT:
        if (s->type != SOCK_STREAM) return -EOPNOTSUPP;
        if (!s->listening) return -EINVAL;
        if ((cancelled = commit(r))) return cancelled;
        e = netconn_accept(c, &r->accepted);
        if (!e) {
            struct socket_object *child = r->created;
            sys_prot_t f = sys_arch_protect(); child->conn = r->accepted;
            child->connected = true; child->send_events = 1; sys_arch_unprotect(f);
            netconn_set_nonblocking(child->conn, 1);
            ip_addr_t peer; u16_t peer_port;
            if (netconn_getaddr(child->conn, &peer, &peer_port, 0) == ERR_OK)
                address_out(&r->address, &peer, peer_port);
            child->peer = r->address;
            if (netconn_getaddr(child->conn, &peer, &peer_port, 1) == ERR_OK)
                address_out(&child->local, &peer, peer_port);
            child->route_address = child->local.address;
            (void)tcpip_callback_wait(urgent_refresh_core, child);
            /* ERROR/SEND notifications can precede installation of conn. */
            f = sys_arch_protect();
            if (child->conn->pending_err) {
                child->error = -error_number(child->conn->pending_err); child->failed = true;
            }
            sys_arch_unprotect(f);
        }
        return error_number(e);
    case OP_SEND:
        if (s->shut & 2) return -EPIPE;
        e = tcpip_callback_wait(route_address_core, r); if (e) return error_number(e);
        if ((cancelled = commit(r))) return cancelled;
        if (s->type == SOCK_STREAM) {
            if (!s->connected) return -ENOTCONN;
            if (r->has_address) return -EISCONN;
            if (!r->bytes) return 0;
            size_t done = 0;
            bool urgent = (r->flags & MSG_OOB) != 0;
            /* fx-bc-nw6: BSD send(MSG_OOB): the urgent pointer names the byte
             * after the last one written; set before output may start. */
            if (urgent) { r->which = 0; r->result = 0; e = tcpip_callback_wait(urgent_send_core, r); if (e) return error_number(e); if (r->result) return r->result; }
            e = netconn_write_partly(c, r->buffer, r->bytes, NETCONN_COPY | NETCONN_DONTBLOCK, &done);
            if (urgent) { r->which = done ? 1 : 2; (void)tcpip_callback_wait(urgent_send_core, r); }
            return done ? (int)done : error_number(e);
        } else {
            if (!r->has_address && !s->connected) return -EDESTADDRREQ;
            struct netbuf *b = netbuf_new(); if (!b) return -ENOBUFS;
            void *data = netbuf_alloc(b, (u16_t)r->bytes);
            if (!data && r->bytes) { netbuf_delete(b); return -ENOBUFS; }
            if (r->bytes) memcpy(data, r->buffer, r->bytes);
            e = r->has_address ? netconn_sendto(c, b, &ip, port) : netconn_send(c, b);
            /* Upstream UDP uses ERR_VAL for the SO_BROADCAST permission
             * check; records and addresses have already been validated. */
            netbuf_delete(b); return e == ERR_VAL ? -EACCES : e ? error_number(e) : (int)r->bytes;
        }
    case OP_RECV:
        if (s->type == SOCK_STREAM) {
            if (!s->connected) return -ENOTCONN;
            if (!r->bytes || s->shut & 1) return 0;
            ip_addr_t peer; u16_t peer_port;
            if (netconn_getaddr(c, &peer, &peer_port, 0) == ERR_OK)
                address_out(&r->address, &peer, peer_port);
            TEST_HOOK(5);
            if ((cancelled = commit(r))) return cancelled;
            if (r->flags & MSG_OOB) return receive_oob(s, r);
            bool peek = (r->flags & MSG_PEEK) != 0;
            unsigned received=0, consumed=0;
            int receive_error=0;
            for (;;) {
                if (!s->tcp_rx && !s->eof && !(peek && consumed)) {
                    e = netconn_recv_tcp_pbuf_flags(c, &s->tcp_rx, NETCONN_DONTBLOCK | NETCONN_NOAUTORCVD | NETCONN_NOFIN);
                    if (e == ERR_WOULDBLOCK && netconn_is_flag_set(c, NETCONN_FIN_RX_PENDING)) {
                        s->eof = true; s->shut |= 1;
                        sys_prot_t g = sys_arch_protect(); socket_poll(s, POLLIN | POLLHUP); sys_arch_unprotect(g);
                    } else if (e == ERR_CLSD) s->eof = true;
                    else if (e) { receive_error=error_number(e);break; }
                    if (!s->tcp_rx) s->eof = true;
                    s->rx_offset = 0;
                }
                if (!s->tcp_rx) break;
                unsigned at = s->rx_offset + (peek ? consumed : 0);
                if (at >= s->tcp_rx->tot_len) { if (!received) receive_error = -EAGAIN; break; }
                unsigned left = s->tcp_rx->tot_len - at;
                unsigned room=r->bytes-received;
                unsigned n = room < left ? room : left;
                /* fx-bc-nw6: one read never spans the urgent mark. */
                uint32_t pos = s->rx_seq + (peek ? consumed : 0), distance = 0;
                sys_prot_t f = sys_arch_protect();
                unsigned kind = urgent_stop(s, pos, &distance);
                uint8_t byte = 0;
                if (kind && !distance && kind != 2 && !received) {
                    (void)pbuf_copy_partial(s->tcp_rx, &byte, 1, (u16_t)at);
                    if (kind == 3) {
                        s->urg_taken = true; s->oob_byte = byte; s->oob_have = true;
                        if (s->oob_hole_count < 8) s->oob_holes[s->oob_hole_count++] = pos;
                    }
                    if (!peek) urgent_hole_drop(s, pos);
                }
                sys_arch_unprotect(f);
                if (kind && !distance) {
                    if (received) break;
                    if (kind != 2) {
                        /* Without SO_OOBINLINE the urgent byte is not stream data. */
                        consumed++;
                        if (!peek) {
                            s->rx_offset++; s->rx_seq++;
                            if (s->rx_offset == s->tcp_rx->tot_len) { pbuf_free(s->tcp_rx); s->tcp_rx = NULL; s->rx_offset = 0; }
                        }
                        continue;
                    }
                    n = 1; /* SO_OOBINLINE: the urgent byte is a read of its own */
                } else if (kind && distance < n) n = distance;
                pbuf_copy_partial(s->tcp_rx, (uint8_t *)r->buffer+received, (u16_t)n, (u16_t)at);
                received+=n; consumed+=n;
                if (!peek) {
                    s->rx_offset += n; s->rx_seq += n;
                    if (s->rx_offset == s->tcp_rx->tot_len) { pbuf_free(s->tcp_rx); s->tcp_rx = NULL; s->rx_offset = 0; }
                }
                if (kind == 2 && !distance) break;
                /* Drain only already queued chains; never wait to fill a read.
                 * PEEK keeps the retained chain and never advances receive credit. */
                if (received>=r->bytes || peek || (kind && distance == n)) break;
            }
            if (!peek) {
                sys_prot_t f = sys_arch_protect();
                if (s->urg_valid && (int32_t)(s->rx_seq - s->urg_mark) >= 0) { s->urg_valid = false; s->urg_arrived = false; }
                sys_arch_unprotect(f);
                if (consumed) (void)netconn_tcp_recvd(c,consumed);
            }
            return received ? (int)received : receive_error;
        } else {
            if ((cancelled = commit(r))) return cancelled;
            if (!s->udp_rx) {
                e = netconn_recv_udp_raw_netbuf_flags(c, &s->udp_rx, NETCONN_DONTBLOCK);
                if (e) return error_number(e);
            }
            r->output_flags=s->udp_rx->p->tot_len>r->bytes?MSG_TRUNC:0;
            unsigned n = s->udp_rx->p->tot_len < r->bytes ? s->udp_rx->p->tot_len : r->bytes;
            pbuf_copy_partial(s->udp_rx->p, r->buffer, (u16_t)n, 0);
            address_out(&r->address, netbuf_fromaddr(s->udp_rx), netbuf_fromport(s->udp_rx));
            if (!(r->flags & MSG_PEEK)) { netbuf_delete(s->udp_rx); s->udp_rx = NULL; }
            return (int)n;
        }
    case OP_NAME:
        if ((cancelled = commit(r))) return cancelled;
        e = netconn_getaddr(c, &ip, &port, r->which ? 0 : 1);
        if (!e) address_out(&r->address, &ip, port);
        return error_number(e);
    case OP_OPTION:
        if ((cancelled = commit(r))) return cancelled;
        return option(r);
    }
    return -EINVAL;
}
static void socket_worker(void *unused)
{
    (void)unused; unsigned batch = 0;
    for (;;) {
        struct request *r; sys_arch_mbox_fetch(&commands, (void **)&r, 0);
        TEST_HOOK(1); /* deterministic pre-commit queue race in the host fixture */
        sys_prot_t f = sys_arch_protect();
        int cancelled = r->cancelled ? r->cancelled : cancellation(r);
        sys_arch_unprotect(f);
        r->result = cancelled ? cancelled : attempt(r);
        if (!cancelled && r->socket) traffic_note(r);
        if (!r->abandoned && r->socket && r->socket->conn) {
            struct socket_object *s = r->socket; ip_addr_t ip; u16_t port;
            struct ciuki_sockaddr_in local = s->local, peer = s->peer;
            if (netconn_getaddr(s->conn, &ip, &port, 1) == ERR_OK) address_out(&local, &ip, port);
            if (netconn_getaddr(s->conn, &ip, &port, 0) == ERR_OK) address_out(&peer, &ip, port);
            sys_prot_t f = sys_arch_protect(); s->local = local; s->peer = peer; sys_arch_unprotect(f);
        }
        f = sys_arch_protect();
        if (r->socket) r->socket->active--;
        r->done = true;
        /* fx-pollherd: a connect or listen result (connecting, connected,
         * listening, failed) is readiness another thread may poll; data and
         * buffer space are announced by notify, a found FIN by attempt. */
        if (!r->abandoned && r->socket && (r->operation == OP_CONNECT || r->operation == OP_LISTEN))
            socket_poll(r->socket, 0);
        /* fx-pollherd round 2: the submitter's own wait (lwIP signals the
         * netconn's op_completed semaphore); `active` fell: the control
         * worker may close or shut the socket now. */
        if (!r->abandoned) { request_direct_wakes++; poll_table_trigger(&r->table); }
        if (r->abandoned) reclaim_request(r);
        sys_arch_unprotect(f); control_kick();
        if (++batch == 16) { batch = 0; cu_yield(); }
    }
}
static void control_worker(void *unused)
{
    (void)unused;
    for (;;) {
        bool worked = false;
        for (unsigned i = 0; sockets && i < CIUKI_SOCKET_MAX; i++) {
            struct socket_object *s = &sockets[i]; sys_prot_t f = sys_arch_protect();
            bool close = s->used && s->closing && !s->active && !s->holds && !s->watchers;
            bool half = s->used && !s->closing && !s->active && s->shut != s->control_shut;
            if ((!close && !half) || s->control) { sys_arch_unprotect(f); continue; }
            s->control = true; unsigned directions = s->shut;
            sys_arch_unprotect(f);
            TEST_HOOK(4); /* host fixture pauses after the exclusive handoff */
            if (close) {
                free_rx(s);
                /* Native close is deferred and bounded by the one-second
                 * transport contract, regardless of an application's option.
                 * Winsock performs its longer interruptible wait before this
                 * exclusive handoff. Never occupy control for 30 seconds. */
                if(s->conn) {
                    netconn_set_nonblocking(s->conn,0);
                    if(s->conn->linger>1)s->conn->linger=1;
                }
                err_t e = ERR_OK;
                int ipx_error=s->ipx ? net_ipx_close(s->ipx) : 0;
                if(ipx_error)e=ERR_WOULDBLOCK;
                else if(s->conn)e=netconn_delete(s->conn);
                f = sys_arch_protect();
                if(ipx_error==IPX_PORT_BUSY) { s->control=false;sys_arch_unprotect(f);cu_sleep(1);continue; } /* fx-sessionr2: as attempt_ipx */
                if (!e) {
                    traffic_retire(s);
                    if (s->type == SOCK_STREAM || s->type == SOCK_SEQPACKET) tcp_count--; else udp_count--;
                    if (s->listening && s->family!=AF_IPX) listeners--;
                    s->used = false; s->conn = NULL;
                } else { s->failed = true; s->error = -error_number(e); }
                s->close_result = error_number(e);
                if (s->family == AF_INET && s->type == SOCK_DGRAM) cu_waiter_wake(&udp_close_waiter);
            } else {
                int ipx_error=s->ipx ? net_ipx_call(s->ipx,IPX_CALL_SHUTDOWN,NULL,
                    directions==3?SHUT_RDWR:directions&2?SHUT_WR:SHUT_RD,0,NULL,NULL) : 0;
                err_t e=s->ipx ? ipx_error ? ERR_WOULDBLOCK : ERR_OK :
                    netconn_shutdown(s->conn,(directions&1)!=0,(directions&2)!=0);
                f = sys_arch_protect();
                if(s->ipx && ipx_error==IPX_PORT_BUSY) { s->control=false;sys_arch_unprotect(f);cu_sleep(1);continue; } /* fx-sessionr2 */
                s->control_shut = directions;
                if (e) { s->failed = true; s->error = -error_number(e); }
            }
            s->control = false;
            /* fx-pollherd: shutdown done, or failed; round 2: also a close,
             * whose submitters waiting for `control` re-test (keyless). */
            socket_poll(s, 0);
            sys_arch_unprotect(f);
            worked = true; cu_yield();
        }
        /* fx-pollherd round 2: its own wait. A kick before the scan above
         * is consumed here only after that scan saw its change; one during
         * the scan keeps control_kicked set and ends the wait at once. */
        sys_prot_t f = sys_arch_protect(); bool sleep = !worked && !control_kicked; control_kicked = false; sys_arch_unprotect(f);
        if (sleep) cu_waiter_wait(&control_waiter, control_ready, NULL, cu_now() + 10);
    }
}
int cu_sockets_init(void)
{
    if (!sockets) return -ENOMEM;
    if (workers_ready) return 0;
    if (!requests && !(requests = kpages_alloc_owner(REQUESTS * sizeof(*requests), MM_NET))) return -ENOMEM;
    /* fx-pollherd round 2: each request's wait and the control worker's,
     * once; they are reused, never cleared (request_new's memset stops
     * before `buffer`). */
    if (!control_waiter_ready) {
        for (unsigned i = 0; i < REQUESTS; i++) cu_waiter_init(&requests[i].waiter);
        cu_waiter_init(&control_waiter);
        cu_waiter_init(&udp_close_waiter);
        sys_prot_t f = sys_arch_protect(); control_waiter_ready = true; sys_arch_unprotect(f);
    }
    if (sys_mbox_new(&commands, REQUESTS) != ERR_OK) return -ENOMEM;
    if (!sys_thread_new("net-sockets", socket_worker, NULL, 32768, 0) ||
        !sys_thread_new("net-control", control_worker, NULL, 32768, 0)) return -ENOMEM;
    workers_ready = true; return 0;
}
static int submit(struct request *r)
{
    r->cancelled = 0; r->committed = false;
    for (;;) {
        /* fx-pollherd round 2: the request's own wait; the control
         * worker's end of `control` wakes the socket's head keyless. */
        unsigned seq = request_snapshot(r); sys_prot_t f = sys_arch_protect();
        int e = cancellation(r);
        if (e) { sys_arch_unprotect(f); return e; }
        if (!r->socket || !r->socket->control) {
            if (r->socket) r->socket->active++;
            r->done = false; r->submitted = true;
            sys_arch_unprotect(f); break;
        }
        sys_arch_unprotect(f); TEST_HOOK(2); request_sleep(r, seq, cu_now() + 1);
    }
    if (sys_mbox_trypost(&commands, r) != ERR_OK) {
        sys_prot_t f = sys_arch_protect(); r->submitted = false;
        if (r->socket) r->socket->active--;
        sys_arch_unprotect(f); return -EAGAIN;
    }
    for (;;) {
        unsigned seq = request_snapshot(r); sys_prot_t f = sys_arch_protect(); bool done = r->done;
        if (!done && !r->committed && !r->cancelled) r->cancelled = cancellation(r);
        sys_arch_unprotect(f);
        if (done) return r->result;
        request_sleep(r, seq, cu_now() + 10);
    }
}
static unsigned process_sockets(struct process *p)
{
    uint64_t seen = 0; unsigned n = 0;
    for (unsigned i = 0; i < CIUKI_OPEN_MAX; i++) {
        struct proc_object *o = file_fd_object(p, (int)i); if (!net_socket_object(o)) continue;
        uint64_t bit = 1ULL << ((struct socket_object *)o - sockets);
        if (!(seen & bit)) { seen |= bit; n++; }
    }
    for (unsigned i = 0; sockets && i < CIUKI_SOCKET_MAX; i++)
        if (sockets[i].used && sockets[i].pending && sockets[i].origin == p && sockets[i].origin_pid == p->pid) n++;
    return n;
}
static struct socket_object *reserve_socket(struct process *p, unsigned type, int *error)
{
    sys_prot_t f = sys_arch_protect();
    const struct ciuki_credential *credential=security_credential(p);
    *error = security_process_live(p) && credential ? 0 : -EACCES;
    if (*error) { sys_arch_unprotect(f); return NULL; }
    if (process_sockets(p) >= CIUKI_SOCKET_PROCESS_MAX) *error = -EMFILE;
    else if (net_socket_count() + file_description_count() + desktop_objects.descriptions >= CIUKI_OPEN_DESCRIPTION_MAX) *error = -ENFILE;
    if (*error) { sys_arch_unprotect(f); return NULL; }
    if (((type == SOCK_STREAM || type == SOCK_SEQPACKET) ? tcp_count >= 32 : udp_count >= 16)) *error = -ENOBUFS;
    struct socket_object *s = NULL;
    for (unsigned i = 0; !*error && sockets && i < CIUKI_SOCKET_MAX; i++) if (!sockets[i].used) {
        s = &sockets[i]; memset(s, 0, sizeof(*s)); s->used = true; s->references = 1;
        s->object = (struct proc_object){ retain, release, true }; s->type = type; s->flags = O_RDWR;
        s->local.family = AF_INET; s->peer.family = AF_INET;
        s->generation = ++object_generation; s->origin = p; s->origin_pid = p->pid; s->pending = true;
        s->security_uid=credential->uid; s->security_session=credential->session_id;
        if (type == SOCK_STREAM || type == SOCK_SEQPACKET) tcp_count++; else udp_count++;
        break;
    }
    if (!s && !*error) *error = -ENOBUFS;
    sys_arch_unprotect(f); return s;
}
int net_socket_create(struct process *p, int family, int type, int protocol)
{
    if (family != AF_INET && family != AF_IPX) return -EAFNOSUPPORT;
    if (type & ~(SOCK_NONBLOCK | SOCK_CLOEXEC | 0xf)) return -EINVAL;
    unsigned base = type & 0xf;
    if (base != SOCK_STREAM && base != SOCK_DGRAM && base != SOCK_RAW && !(family==AF_IPX && base==SOCK_SEQPACKET)) return -ESOCKTNOSUPPORT;
    if (family==AF_INET && protocol && protocol != (base == SOCK_STREAM ? IPPROTO_TCP : base == SOCK_RAW ? IPPROTO_ICMP : IPPROTO_UDP)) return -EPROTONOSUPPORT;
    if (base == SOCK_RAW && (family==AF_IPX || protocol != IPPROTO_ICMP)) return -EPROTONOSUPPORT;
    if(family==AF_IPX && protocol && (base==SOCK_DGRAM ? protocol<NSPROTO_IPX || protocol>NSPROTO_IPX+255 : protocol!=NSPROTO_SPX && protocol!=NSPROTO_SPXII))return -EPROTONOSUPPORT;
    if (!workers_ready) return -ENOBUFS;
    int fd = file_fd_reserve(p); if (fd < 0) return fd;
    int e; struct socket_object *s = reserve_socket(p, base, &e); if (!s) { file_fd_cancel(p, fd); return e; }
    s->family=(unsigned)family; s->protocol=(unsigned)protocol;
    s->flags |= type & SOCK_NONBLOCK ? O_NONBLOCK : 0;
    struct request *r = request_new(s);
    if (!r) { s->pending = false; release(&s->object); file_fd_cancel(p, fd); return -ENOBUFS; }
    r->created = s; r->reserved_process = p; r->reserved_fd = fd;
    r->operation = OP_NEW; e = submit(r);
    if (!e) {
        e = file_fd_publish(p, fd, &s->object, type & SOCK_CLOEXEC ? FD_CLOEXEC : 0);
        if (e >= 0) { s->pending = false; r->created = NULL; r->reserved_process = NULL; e = 0; }
    }
    request_free(r);
    if (e) return e;
    return fd;
}
static struct request *for_fd(struct process *p, int fd, int *error, const struct net_socket_ref *ref)
{
    sys_prot_t f = sys_arch_protect();
    struct socket_object *s = lookup_captured(p, fd, error, ref);
    struct request *r = s ? request_new(s) : NULL;
    if (r) { r->process = p; r->fd = fd; r->fd_generation = p->fd_generation[fd]; }
    else if (s) *error = -ENOBUFS;
    sys_arch_unprotect(f);
    return r;
}
int net_socket_bind(struct process *p, int fd, const struct ciuki_sockaddr_in *a, const struct net_socket_ref *ref)
{
    int e; struct request *r = for_fd(p, fd, &e, ref); if (!r) return e;
    e = r->socket->family==AF_IPX ? 0 : address_check(a, false);
    if (!e) { r->operation = OP_BIND; r->address = *a; e = submit(r); }
    request_free(r); return e;
}
int net_socket_connect(struct process *p, int fd, const struct ciuki_sockaddr_in *a, const struct net_socket_ref *ref)
{
    int e; struct request *r = for_fd(p, fd, &e, ref); if (!r) return e;
    struct socket_object *s = r->socket; unsigned generation = r->fd_generation;
    e = s->family==AF_IPX ? 0 : address_check(a, s->type == SOCK_DGRAM);
    if (!e) {
        r->operation = OP_CONNECT; r->address = *a;
        uint64_t end = s->send_ms ? cu_now() + s->send_ms : UINT64_MAX;
        r->deadline = end; e = submit(r);
        while (e == -EINPROGRESS && !(s->flags & O_NONBLOCK)) {
            TEST_HOOK(3);
            /* fx-pollherd round 2: a connect result is SENDPLUS (POLLOUT)
             * or ERROR (keyless) on this socket's head (notify), or the
             * worker's keyless connect result. */
            request_interest(r, POLLOUT);
            unsigned seq = request_snapshot(r);
            if (!still_open(p, fd, generation, s)) { e = -EBADF; break; }
            if (interrupted(p)) { e = -EINTR; break; }
            if(s->family==AF_IPX)ipx_sync(s);
            if (!s->connecting) { e = s->connect_result ? s->connect_result : s->connected ? 0 : -ENOTCONN; break; }
            if (cu_now() >= end) { e = -ETIMEDOUT; break; }
            request_sleep(r, seq, cu_now() + 1);
        }
    }
    request_free(r); return e;
}
int net_socket_listen(struct process *p, int fd, int backlog, const struct net_socket_ref *ref)
{
    if (backlog < 1) return -EINVAL;
    int e; struct request *r = for_fd(p, fd, &e, ref); if (!r) return e;
    r->operation = OP_LISTEN; r->which = backlog > 4 ? 4 : (unsigned)backlog;
    e = submit(r); request_free(r); return e;
}
static int retry(struct process *p, int fd, struct request *r, unsigned timeout)
{
    /* SO_*TIMEO bounds blocking waits, not a nonblocking worker attempt.
     * Queuing delay must not hide ready data or send-buffer capacity. */
    if ((r->socket->flags & O_NONBLOCK) || (r->flags & MSG_DONTWAIT)) timeout = 0;
    unsigned gen = r->fd_generation; uint64_t end = timeout ? cu_now() + timeout : UINT64_MAX;
    r->deadline = end;
    /* fx-pollherd round 2: what makes a refused attempt worth repeating,
     * as lwIP's event_callback matches a select waiter (RCVPLUS: POLLIN,
     * SENDPLUS: POLLOUT, ERROR: any) and Linux's sk_wait_data / sk_stream_
     * wait_memory wait on the socket's own queue. Keyless changes (error,
     * close, shutdown, IPX endpoint events) meet any key. */
    request_interest(r, r->operation == OP_SEND ? POLLOUT : POLLIN | POLLPRI);
    for (;;) {
        unsigned seq = request_snapshot(r);
        if (!still_open(p, fd, gen, r->socket)) return -EBADF;
        if (interrupted(p)) return -EINTR;
        int e = submit(r);
        if (e != -EAGAIN || (r->socket->flags & O_NONBLOCK) || (r->flags & MSG_DONTWAIT)) return e;
        if (cu_now() >= end) return -EAGAIN;
        request_sleep(r, seq, cu_now() + 1);
    }
}
int net_socket_accept(struct process *p, int fd, struct ciuki_sockaddr_in *a, const struct net_socket_ref *ref)
{
    int e; struct request *r = for_fd(p, fd, &e, ref); if (!r) return e;
    if (r->socket->type != SOCK_STREAM && r->socket->type != SOCK_SEQPACKET) { request_free(r); return -EOPNOTSUPP; }
    int slot = file_fd_reserve(p); if (slot < 0) { request_free(r); return slot; }
    struct socket_object *child = reserve_socket(p, r->socket->type, &e);
    if (!child) { file_fd_cancel(p, slot); request_free(r); return e; }
    child->holds++;
    r->created = child; r->reserved_process = p; r->reserved_fd = slot;
    r->operation = OP_ACCEPT;
    e = retry(p, fd, r, r->socket->receive_ms);
    if (!e) {
        e = file_fd_publish(p, slot, &child->object, 0);
        if (e >= 0) {
            if (a) *a = r->address;
            child->pending = false; child->holds--; r->created = NULL; r->reserved_process = NULL; e = 0;
        }
    }
    request_free(r);
    if (e) return e;
    return slot;
}
/* fx-q3fps30: a nonblocking receive on a datagram socket with nothing queued
 * is answered by the caller, as Linux's udp_recvmsg finds its receive queue
 * empty under the socket lock and lwIP's own lwip_recvfrom finds the netconn
 * mailbox empty in the caller's thread (netconn_recv_data, NETCONN_DONTBLOCK).
 * Before, every such call was handed to the socket worker and waited for it:
 * two task switches for -EAGAIN. A game polls each of its sockets several
 * times a frame (Quake III's NET_GetPacket from every Sys_GetEvent: trial
 * package upd13f, 227-312 calls a second, 211 us each, 48-66 ms a second).
 * Only the plain empty case is taken here: the test is readiness()'s own
 * POLLIN condition, and anything else a receive can report (pending error,
 * shutdown, network down, close in progress, queued data) goes to the worker
 * as before. IPX asks the endpoint itself (a zero-byte peek returns exactly
 * what the receive would for an empty queue). */
static uint64_t receive_empty_answers, receive_worker_calls;
static unsigned mailbox_count(sys_mbox_t box);
static bool receive_empty(struct socket_object *s)
{
    if (s->type != SOCK_DGRAM || s->control || s->closing || s->network_down || s->error || s->failed ||
        (s->shut & 1) || s->eof) return false;
    if (s->family == AF_IPX) {
        unsigned out = 0;
        return s->ipx && net_ipx_call(s->ipx, IPX_CALL_RECV, NULL, 0, MSG_PEEK, NULL, &out) == -EAGAIN;
    }
    /* lwIP 2.2.1 api_lib.c netconn_recv_data 597-611: an empty mailbox is
     * ERR_WOULDBLOCK unless an error is pending or the mailbox is closed. */
    return s->conn && !s->udp_rx && s->receive_events <= 0 && s->conn->pending_err == ERR_OK &&
           !(s->conn->flags & NETCONN_FLAG_MBOXCLOSED) && !mailbox_count(s->conn->recvmbox);
}
void net_socket_receive_stats(uint64_t *empty, uint64_t *worker)
{
    sys_prot_t f = sys_arch_protect();
    if (empty) *empty = receive_empty_answers;
    if (worker) *worker = receive_worker_calls;
    sys_arch_unprotect(f);
}
static int socket_io(struct process *p, int fd, void *buffer, unsigned bytes, unsigned flags,
                  struct ciuki_sockaddr_in *a, bool send, const struct net_socket_ref *ref, unsigned *output_flags)
{
    if (bytes > CIUKI_SOCKET_IO_MAX || flags & ~(MSG_DONTWAIT | MSG_OOB | (send ? MSG_NOSIGNAL : MSG_PEEK))) return -EINVAL;
    int e; struct request *r = for_fd(p, fd, &e, ref); if (!r) return e;
    struct socket_object *s = r->socket;
    /* fx-bc-nw6: out-of-band data is TCP urgent data only. */
    if ((flags & MSG_OOB) && (s->type != SOCK_STREAM || s->family == AF_IPX)) { request_free(r); return -EOPNOTSUPP; }
    if (send && s->type != SOCK_STREAM && bytes > CIUKI_UDP_MAX) { request_free(r); return -EMSGSIZE; }
    if (send && s->type == SOCK_RAW && a && a->port) { request_free(r); return -EINVAL; }
    r->operation = send ? OP_SEND : OP_RECV; r->bytes = bytes; r->flags = flags;
    r->has_address = send && a;
    if (send && a) { e = s->family==AF_IPX ? 0 : address_check(a, false); if (e) { request_free(r); return e; } r->address = *a; }
    if (send && bytes) memcpy(r->buffer, buffer, bytes);
    if (!send && !(flags & MSG_OOB) && ((s->flags & O_NONBLOCK) || (flags & MSG_DONTWAIT)) &&
        still_open(p, fd, r->fd_generation, s) && !interrupted(p) && receive_empty(s)) {
        sys_prot_t f = sys_arch_protect(); receive_empty_answers++; sys_arch_unprotect(f);
        request_free(r); return -EAGAIN;
    }
    if (!send) { sys_prot_t f = sys_arch_protect(); receive_worker_calls++; sys_arch_unprotect(f); }
    e = retry(p, fd, r, send ? s->send_ms : s->receive_ms);
    if (!send && e >= 0) {
        if (e) memcpy(buffer, r->buffer, (unsigned)e);
        if (a) *a = r->address;
        if (output_flags) *output_flags=r->output_flags;
    }
    if (e == -EPIPE && send && !(flags & MSG_NOSIGNAL)) {
        struct proc_thread *t = proc_thread_for(g_current); if (t) proc_signal_pipe(t);
    }
    request_free(r); return e;
}
int net_socket_io(struct process *p,int fd,void *buffer,unsigned bytes,unsigned flags,
                  struct ciuki_sockaddr_in *a,bool send,const struct net_socket_ref *ref)
{ return socket_io(p,fd,buffer,bytes,flags,a,send,ref,NULL); }
int net_socket_receive(struct process *p,int fd,void *buffer,unsigned bytes,unsigned flags,
                       struct ciuki_sockaddr_in *a,const struct net_socket_ref *ref,unsigned *out)
{ *out=0;return socket_io(p,fd,buffer,bytes,flags,a,false,ref,out); }
int net_socket_shutdown(struct process *p, int fd, unsigned how, const struct net_socket_ref *ref)
{
    if (how > SHUT_RDWR) return -EINVAL;
    sys_prot_t f = sys_arch_protect(); int e;
    struct socket_object *s = lookup_captured(p, fd, &e, ref);
    if (!s) { sys_arch_unprotect(f); return e; }
    if (s->type != SOCK_STREAM && s->type != SOCK_SEQPACKET) e = -EOPNOTSUPP;
    else if (!s->connected) e = -ENOTCONN;
    else { s->shut |= how == SHUT_RD ? 1 : how == SHUT_WR ? 2 : 3; socket_poll(s, 0); }
    sys_arch_unprotect(f); if (e) return e;
    control_kick(); return 0;
}
int net_socket_name(struct process *p, int fd, unsigned which, struct ciuki_sockaddr_in *out, const struct net_socket_ref *ref)
{
    if (which > 1) return -EINVAL;
    sys_prot_t f = sys_arch_protect(); int e;
    struct socket_object *s = lookup_captured(p, fd, &e, ref);
    if(s && s->family==AF_IPX) {
        sys_arch_unprotect(f);
        struct request *r=for_fd(p,fd,&e,ref);if(!r)return e;
        r->operation=OP_NAME;r->which=which;e=submit(r);
        if(!e)*out=r->address;request_free(r);return e;
    }
    if (s && which && !s->connected) e = -ENOTCONN;
    if (s && !e) *out = which ? s->peer : s->local;
    sys_arch_unprotect(f); return e;
}
int net_socket_option(struct process *p, int fd, unsigned set, int level, int name, void *value, unsigned *length, const struct net_socket_ref *ref)
{
    if (set > 1 || *length > 65535) return -EINVAL;
    int e; struct request *r = for_fd(p, fd, &e, ref); if (!r) return e == -ENOBUFS ? -ENOMEM : e;
    r->operation = OP_OPTION; r->which = set; r->level = (unsigned)level; r->option = (unsigned)name; r->length = *length;
    unsigned input=set?*length:0;
    if(!set && r->socket->family==AF_IPX) {
        if(name==IPX_ADDRESS)input=sizeof(struct ciuki_ipx_address_data);
        if(name==IPX_GETNETINFO || name==IPX_GETNETINFO_NORIP)input=sizeof(struct ciuki_ipx_netnum_data);
    }
    if(input>32 || input>*length) { request_free(r);return -EINVAL; }
    if(input)memcpy(r->buffer,value,input);
    e = submit(r);
    if (!e && !set) { unsigned n = *length < r->length ? *length : r->length; memcpy(value, r->buffer, n); *length = r->length; }
    request_free(r); return e;
}

extern int channel_poll_events(struct desktop_description *) __attribute__((weak));
extern bool channel_poll_depend(struct desktop_description *, bool) __attribute__((weak));
extern int channel_listen_poll_events(struct process *, const struct desktop_description *) __attribute__((weak));
/* fx-26: state-change readiness of /dev/mixer (audio_dev.c) and /dev/media
 * (media_dev.c): POLLIN while the description has not read the current state. */
extern int audio_mixer_poll_events(struct file_description *) __attribute__((weak));
extern int media_poll_events(struct file_description *) __attribute__((weak));
/* fx-idlework2: /dev/session (core/session_events.c), /dev/net
 * (drivers/net_dev.c) and an armed directory watch (proc/dirwatch.c). */
extern int session_poll_events(struct file_description *) __attribute__((weak));
extern int net_poll_events(struct file_description *) __attribute__((weak));
extern int file_dir_watch_events(struct file_description *) __attribute__((weak));
static unsigned mailbox_count(sys_mbox_t box)
{
    extern unsigned cu_mbox_count(sys_mbox_t); return box ? cu_mbox_count(box) : 0;
}
extern bool grant_input_readable(const struct desktop_description *) __attribute__((weak));
static int readiness(struct process *p, int fd, struct proc_object *o)
{
    if (net_socket_object(o)) {
        struct socket_object *s = (void *)o;
        if (!socket_subject(p,s)) return POLLNVAL;
        if(s->family==AF_IPX) { ipx_sync(s); return net_ipx_events(s->ipx); }
        int events = 0;
        if (s->tcp_rx || s->udp_rx || s->eof || s->receive_events > 0 || (s->shut & 1) ||
            (!s->control && s->conn && netconn_is_flag_set(s->conn, NETCONN_FIN_RX_PENDING)) ||
            (!s->control && s->conn && (mailbox_count(s->listening ? s->conn->acceptmbox : s->conn->recvmbox)))) events |= POLLIN;
        if (!s->connecting && !s->listening && (s->send_events || s->failed || (s->shut & 2))) events |= POLLOUT;
        if (s->error) events |= POLLERR;
        if (s->closing || s->failed || ((s->shut & 3) == 3)) events |= POLLHUP;
        sys_prot_t f = sys_arch_protect();
        if (s->type == SOCK_STREAM && urgent_pending(s)) events |= POLLPRI;
        sys_arch_unprotect(f);
        return events;
    }
    struct file_description *file = file_fd(p, fd);
    if (file) {
        if (file->node->kind == PX_MIXER) return audio_mixer_poll_events ? audio_mixer_poll_events(file) : POLLNVAL;
        if (file->node->kind == PX_MEDIA) return media_poll_events ? media_poll_events(file) : POLLNVAL;
        if (file->node->kind == PX_SESSION) return session_poll_events ? session_poll_events(file) : POLLNVAL;
        if (file->node->kind == PX_NET) return net_poll_events ? net_poll_events(file) : POLLNVAL;
        if (file->node->kind == PX_DIRECTORY && file->dir_watch && file_dir_watch_events) return file_dir_watch_events(file);
        if (file->node->kind != PX_FILE && file->node->kind != PX_DIRECTORY &&
            file->node->kind != PX_MNT && file->node->kind != PX_DEV) return POLLNVAL;
        unsigned mode = file->flags & O_ACCMODE;
        return (mode != O_WRONLY ? POLLIN : 0) | (mode != O_RDONLY ? POLLOUT : 0);
    }
    struct desktop_description *d = desktop_fd(p, fd);
    if (d && d->kind == DESKTOP_CHANNEL) return channel_poll_events ? channel_poll_events(d) : POLLNVAL;
    /* fx-acceptwake: a listening descriptor is readable while a connection waits. */
    if (d && d->kind == DESKTOP_LISTEN) return channel_listen_poll_events ? channel_listen_poll_events(p, d) : POLLNVAL;
    /* fx-lockspin: readable only for the domain the queue feeds now
     * (proc/grants.c); fixtures without the grant layer keep the queue test. */
    if (d && d->kind == DESKTOP_INPUT) {
        if (grant_input_readable) return grant_input_readable(d) ? POLLIN : 0;
        struct input_stats state; input_snapshot(&state); return state.pending ? POLLIN : 0;
    }
    return POLLNVAL;
}
/* fx-pollherd: the head on which a descriptor's readiness is published
 * (the object's own wait queue head). 0: always ready (a plain file) or
 * invalid (POLLNVAL): nothing to register. Under the short protection.
 * Round 2: every device object has its own head (ciuki/pollwait.h), an IPX
 * socket uses its socket's, and a listening descriptor the head of its
 * service (channel_poll_head). */
static struct poll_head *readiness_head(struct process *p, int fd, struct proc_object *o)
{
    if (net_socket_object(o)) return &((struct socket_object *)o)->poll;
    struct file_description *file = file_fd(p, fd);
    if (file) {
        switch (file->node->kind) {
        case PX_MIXER: return audio_mixer_poll_head ? audio_mixer_poll_head() : NULL;
        case PX_MEDIA: return media_poll_head ? media_poll_head() : NULL;
        case PX_SESSION: return session_poll_head ? session_poll_head() : NULL;
        case PX_NET: return net_state_poll_head ? net_state_poll_head() : NULL;
        case PX_DIRECTORY: return file->dir_watch ? &file->dir_poll : NULL;
        default: return NULL;
        }
    }
    struct desktop_description *d = desktop_fd(p, fd);
    if (d && (d->kind == DESKTOP_CHANNEL || d->kind == DESKTOP_LISTEN)) return channel_poll_head ? channel_poll_head(d) : NULL;
    if (d && d->kind == DESKTOP_INPUT) return input_poll_head ? input_poll_head() : NULL;
    return NULL;
}
/* The sleep predicate (poll_schedule_timeout's `triggered`), evaluated by
 * kwait_wait_until under the protection: an object of this call changed.
 * Round 2: no device sequence; every publisher walks its own head at once. */
static bool poll_ready(void *arg)
{
    const struct poll_operation *op = arg;
    return op->table.triggered;
}
/* __pollwake: make this call's task runnable (protection held); from an
 * interrupt-safe publisher in O(1) (net_poll_publish, net_ipx_changed). */
static void poll_table_wake(struct poll_table *t, bool any_context)
{
    struct poll_operation *op = t->owner;
    poll_counters.wakes++;
    if (any_context) cu_waiter_wake_any(&op->waiter); else cu_waiter_wake(&op->waiter);
}
static void poll_free(void *arg)
{
    struct poll_operation *op = arg;
    /* poll_freewait: off every head and off the blocked list before the
     * captured objects are released and before the caller's stack goes. */
    sys_prot_t f = sys_arch_protect();
    for (unsigned i = 0; i < op->count; i++) poll_entry_remove(&op->entries[i]);
    if (op->linked) {
        struct poll_operation **at = &pollers;
        while (*at && *at != op) at = &(*at)->next;
        if (*at) *at = op->next;
        op->linked = false; op->next = NULL;
    }
    sys_arch_unprotect(f);
    bool closing = false;
    for (unsigned i = 0; i < op->count; i++) if (op->objects[i]) {
        if (net_socket_object(op->objects[i])) {
            struct socket_object *s = (struct socket_object *)op->objects[i];
            f = sys_arch_protect(); s->watchers--; closing |= s->closing; sys_arch_unprotect(f);
        } else op->objects[i]->release(op->objects[i]);
    }
    if (op->waiter_ready) { cu_waiter_free(&op->waiter); op->waiter_ready = false; }
    op->count = 0;
    /* The control worker closes a socket once its last watcher is gone;
     * nothing else in the adapter waits for a poll to end. */
    if (closing) control_kick();
}
void net_poll_drop(void *arg) { poll_free(arg); }
static void poll_abandon(void *arg)
{
    struct poll_operation *op = arg; void (*outer)(void *) = op->outer_cleanup; void *value = op->outer_operation;
    poll_free(op); if (outer) outer(value);
}
int net_poll_capture(struct process *p, const struct ciuki_pollfd *fds, unsigned count, struct poll_operation *op)
{
    if (count > CIUKI_OPEN_MAX) return -EINVAL;
    for (unsigned i = 0; i < count; i++)
        if ((unsigned)(uint16_t)fds[i].events & ~(POLLIN | POLLPRI | POLLOUT | POLLERR | POLLHUP | POLLNVAL)) return -EINVAL;
    /* Every caller already owns a kernel stack. A blocked shell wait must
     * not consume a scarce shared socket buffer or global capture slot. */
    memset(op, 0, sizeof(*op));
    op->count = count;
    sys_prot_t f = sys_arch_protect();
    for (unsigned i = 0; i < count; i++) {
        struct proc_object *o = file_fd_object(p, fds[i].fd); op->objects[i] = o;
        if (o) {
            op->generations[i] = p->fd_generation[fds[i].fd];
            if (net_socket_object(o)) ((struct socket_object *)o)->watchers++;
            else o->retain(o);
        }
    }
    sys_arch_unprotect(f);
    return 0;
}
/* The first blocking pass (poll_initwait): this call's table and wait, its
 * descriptors for fd wakes and its place on the blocked list for fd and
 * signal wakes. Before the first scan, so that nothing published after
 * this point can be missed. */
static void poll_begin(struct process *p, const struct ciuki_pollfd *fds, unsigned count, struct poll_operation *op)
{
    poll_table_setup(&op->table, poll_table_wake, op);
    cu_waiter_init(&op->waiter); op->waiter_ready = true;
    op->process = p; op->task = g_current;
    for (unsigned i = 0; i < count; i++)
        if (fds[i].fd >= 0 && fds[i].fd < CIUKI_OPEN_MAX) op->fds[fds[i].fd / 32] |= 1u << (fds[i].fd % 32);
    sys_prot_t f = sys_arch_protect();
    op->next = pollers; pollers = op; op->linked = true;
    sys_arch_unprotect(f);
}
static int poll_run(struct process *p, struct ciuki_pollfd *fds, unsigned count, int timeout, struct poll_operation *op)
{
    sys_prot_t f;
    uint64_t deadline = timeout >= 0 ? cu_now() + (unsigned)timeout : UINT64_MAX;
    /* Linux do_poll: a zero timeout registers nothing (pt->_qproc = NULL). */
    if (timeout && !op->linked) poll_begin(p, fds, count, op);
    int result;
    for (;;) {
        result = 0;
        f = sys_arch_protect(); op->table.triggered = false; sys_arch_unprotect(f);
        /* Registration on the first pass only, and none after a ready
         * descriptor (do_poll clears pt->_qproc): the call returns. */
        bool registering = timeout && !op->registered;
        for (unsigned i = 0; i < count; i++) {
            fds[i].revents = 0; if (fds[i].fd < 0) continue;
            f = sys_arch_protect();
            struct proc_object *o = op->objects[i];
            if (!o || file_fd_object(p, fds[i].fd) != o || p->fd_generation[fds[i].fd] != op->generations[i]) fds[i].revents = POLLNVAL;
            else {
                if (registering && !result) {
                    /* __pollwait before the readiness test (vfs_poll calls
                     * poll_wait first): a change after this line wakes us,
                     * one before it is seen by the test. */
                    struct poll_head *h = readiness_head(p, fds[i].fd, o);
                    if (h) poll_entry_add(&op->table, &op->entries[i], h,
                        ((uint32_t)(uint16_t)fds[i].events & (POLLIN | POLLPRI | POLLOUT)) | POLLERR | POLLHUP);
                }
                fds[i].revents = (int16_t)(readiness(p, fds[i].fd, o) & (fds[i].events | POLLERR | POLLHUP | POLLNVAL));
            }
            sys_arch_unprotect(f);
            result += fds[i].revents != 0;
        }
        if (registering) op->registered = true;
        if (result || !timeout) break;
        if (interrupted(p)) { result = -EINTR; break; }
        if (cu_now() >= deadline) break;
        /* A poller has one reservation edge, like a VFS polling client.
         * Select the first outstanding request among channel reads.
         * Refresh after spurious wakes/handler changes, and retire on every
         * return (timeout, signal, close, readiness or process cleanup). */
        struct desktop_description *donated = NULL;
        if (channel_poll_depend) for (unsigned i = 0; i < count; i++) {
            struct proc_object *o = op->objects[i];
            if ((fds[i].events & POLLIN) && o && file_fd_object(p, fds[i].fd) == o &&
                p->fd_generation[fds[i].fd] == op->generations[i] && desktop_object_is_channel(o)) {
                if (channel_poll_depend((struct desktop_description *)o, true)) {
                    donated = (struct desktop_description *)o;
                    break;
                }
            }
        }
        f = sys_arch_protect(); poll_counters.sleeps++; sys_arch_unprotect(f);
        cu_waiter_wait(&op->waiter, poll_ready, op, deadline);
        if (donated) channel_poll_depend(donated, false);
    }
    return result;
}
/* An owned capture lives in this frame, not in the caller's: net_poll's
 * own frame stays small when the syscall passes its capture. */
static __attribute__((noinline)) int poll_owned(struct process *p, struct ciuki_pollfd *fds, unsigned count, int timeout)
{
    struct poll_operation local;
    int e = net_poll_capture(p, fds, count, &local); if (e) return e;
    struct poll_operation *op = &local;
    op->thread = proc_thread_for(g_current);
    if (op->thread) {
        op->outer_cleanup = op->thread->cleanup; op->outer_operation = op->thread->operation;
        op->thread->cleanup = poll_abandon; op->thread->operation = op;
    }
    int result = poll_run(p, fds, count, timeout, op);
    if (op->thread) { op->thread->cleanup = op->outer_cleanup; op->thread->operation = op->outer_operation; }
    poll_free(op);
    return result;
}
int net_poll(struct process *p, struct ciuki_pollfd *fds, unsigned count, int timeout, struct poll_operation *capture)
{
    if (count > CIUKI_OPEN_MAX || timeout < -1) return -EINVAL;
    if (!capture) return poll_owned(p, fds, count, timeout);
    return poll_run(p, fds, count, timeout, capture);
}
struct dns_request {
    char name[254];
    uint32_t address;
    int status;
    unsigned generation;
    uint32_t owner, token;
    bool used, done, abandoned;
    uint64_t started;
    /* fx-pollherd round 2: the synchronous caller's own wait (on its
     * stack), woken by dns_done; 0 for an asynchronous or abandoned
     * lookup. Before, every resolver caller slept on the shared queue. */
    struct cu_waiter *wake;
};
static struct dns_request lookups[CIUKI_DNS_MAX];
static unsigned resolver_generation = 1;
/* fx-resolvqual: one lookup tries every configured server in order, each
 * with upstream's schedule (DNS_TMR_INTERVAL 1 s; sends at 0, 1, 2 and 4 s,
 * DNS_MAX_RETRIES 4: the server is given up at 7 s), and Windows 98 asks the
 * next server whenever one does not respond (Resource Kit, "Using DNS for
 * Name Resolution"). The waiter's deadline covers all DNS_MAX_SERVERS
 * schedules plus one timer tick; upstream ends the lookup first. */
#define RESOLVE_DEADLINE_MS (DNS_MAX_SERVERS * 7000u + 1000u)
/* Patch 0016: the outcome named for the dns_done calls that follow (core
 * thread): 1 no such name or no A record, 2 no server answered, 3 failure. */
static int dns_failure = 3;
void ciuki_dns_found_status(unsigned status) { ciuki_lwip_assert_core(); dns_failure = (int)status; }
/* f6-22: the first answer and the first failure after each DNS server change
 * are protected records; the totals go into the `[net] stack` line. The
 * looked-up name is not recorded. Core thread only. */
static unsigned resolver_recorded_generation, resolver_answers, resolver_failures;
static bool resolver_answer_recorded, resolver_failure_recorded;
void ciuki_resolver_counts(unsigned *answers, unsigned *failures)
{ *answers = resolver_answers; *failures = resolver_failures; }
static void dotted_text(uint32_t address, char out[16])
{
    const uint8_t *b = (const uint8_t *)&address; char *p = out;
    for (unsigned i = 0; i < 4; i++) {
        unsigned v = b[i];
        if (v >= 100) *p++ = (char)('0' + v / 100);
        if (v >= 10) *p++ = (char)('0' + v / 10 % 10);
        *p++ = (char)('0' + v % 10);
        *p++ = i < 3 ? '.' : 0;
    }
}
static void resolver_record(const struct dns_request *r, bool answered, uint32_t address)
{
    ciuki_lwip_assert_core();
    if (resolver_recorded_generation != r->generation) {
        resolver_recorded_generation = r->generation;
        resolver_answer_recorded = resolver_failure_recorded = false;
    }
    if (answered) resolver_answers++; else resolver_failures++;
    if (answered ? resolver_answer_recorded : resolver_failure_recorded) return;
    if (answered) resolver_answer_recorded = true; else resolver_failure_recorded = true;
    char ip[16], first[16], second[16];
    dotted_text(address, ip);
    const ip_addr_t *a = dns_getserver(0), *b = dns_getserver(1);
    dotted_text(a ? ip4_addr_get_u32(ip_2_ip4(a)) : 0, first);
    dotted_text(b ? ip4_addr_get_u32(ip_2_ip4(b)) : 0, second);
    klog("[net] resolver %s ip=%s servers=%s,%s elapsed_ms=%llu generation=%u",
         answered ? "first_answer" : "first_failure", ip, first, second,
         (unsigned long long)(cu_now() - r->started), r->generation);
}
/* The netif status callback runs AFTER upstream may abort/free TCP PCBs.
 * Retained endpoint/route state also identifies those sockets and listeners. */
void ciuki_sockets_address_lost(uint32_t address)
{
    ciuki_lwip_assert_core();
    sys_prot_t f = sys_arch_protect();
    for (unsigned i = 0; sockets && i < CIUKI_SOCKET_MAX; i++) {
        struct socket_object *s = &sockets[i];
        if (!s->used || s->closing || !s->conn) continue;
        uint32_t local = s->local.address;
        if (!local && s->conn->pcb.ip) local = ip4_addr_get_u32(ip_2_ip4(&s->conn->pcb.ip->local_ip));
        if (local == address || s->route_address == address) {
            s->network_down = true; s->error = ENETDOWN; s->failed = true;
            if (s->connecting || s->connect_result == -EINPROGRESS) s->connect_result = -ENETDOWN;
            s->connecting = false;
            socket_poll(s, 0);
        }
    }
    sys_arch_unprotect(f);
}
void ciuki_dns_servers_changed(void)
{
    ciuki_lwip_assert_core();
    sys_prot_t f = sys_arch_protect(); resolver_generation++;
    sys_arch_unprotect(f); /* fx-pollherd round 2: read by dns_done only; nobody waits for it */
}
static void dns_done(const char *name, const ip_addr_t *address, void *arg)
{
    (void)name; struct dns_request *r = arg; sys_prot_t f = sys_arch_protect();
    /* Status 1 for a Name Error or no A record, 2 when no server answered
     * (patch 0016); a server change (stale generation) is a failure. */
    r->status = r->generation != resolver_generation ? 3 : address ? 0 : dns_failure;
    r->address = address ? ip4_addr_get_u32(ip_2_ip4(address)) : 0;
    struct dns_request copy = *r;
    r->done = true; if (r->abandoned) r->used = false;
    if (r->wake) cu_waiter_wake(r->wake);
    sys_arch_unprotect(f);
    resolver_record(&copy, !copy.status, copy.address);
}
static void dns_start(void *arg)
{
    struct dns_request *r = arg; ip_addr_t address;
    err_t e = dns_gethostbyname(r->name, &address, dns_done, r);
    if (e == ERR_OK) dns_done(r->name, &address, r);
    else if (e != ERR_INPROGRESS) dns_done(r->name, NULL, r);
}
static bool dns_name(const char *name)
{
    unsigned label = 0, length = 0;
    for (const unsigned char *p = (const void *)name; *p; p++) {
        if (++length > 253) return false;
        if (*p == '.') { if (!label || p[-1] == '-') return false; label = 0; continue; }
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-')) return false;
        if ((!label && *p == '-') || ++label > 63) return false;
    }
    return length && name[length - 1] != '-' && (label || name[length - 1] == '.');
}
struct dns_waiter { struct dns_request *request; void (*outer)(void *); void *value; };
static bool dns_answered(void *arg) { return ((const struct dns_request *)arg)->done; }
static void dns_abandon(void *arg)
{
    struct dns_waiter *w = arg; sys_prot_t f = sys_arch_protect();
    w->request->abandoned = true; w->request->wake = NULL; if (w->request->done) w->request->used = false;
    sys_arch_unprotect(f); if (w->outer) w->outer(w->value);
}
static struct { char name[64]; uint32_t address; } resolve_overrides[NET_RESOLVE_OVERRIDES];
int net_resolve_override(const char *name, uint32_t address)
{
    if (!name || strlen(name) >= sizeof(resolve_overrides[0].name) || !dns_name(name)) return -EINVAL;
    sys_prot_t f = sys_arch_protect(); int slot = -1;
    for (unsigned i = 0; i < NET_RESOLVE_OVERRIDES; i++) {
        if (!strncmp(resolve_overrides[i].name, name, sizeof(resolve_overrides[i].name))) { slot = (int)i; break; }
        if (slot < 0 && !resolve_overrides[i].address) slot = (int)i;
    }
    if (slot < 0) { sys_arch_unprotect(f); return -ENOSPC; }
    if (address) { memcpy(resolve_overrides[slot].name, name, strlen(name) + 1); resolve_overrides[slot].address = address; }
    else memset(&resolve_overrides[slot], 0, sizeof(resolve_overrides[slot]));
    sys_arch_unprotect(f);
    return 0;
}
static bool resolve_overridden(const char *name, uint32_t *address)
{
    bool found = false; sys_prot_t f = sys_arch_protect();
    for (unsigned i = 0; i < NET_RESOLVE_OVERRIDES && !found; i++)
        if (resolve_overrides[i].address && !strncmp(resolve_overrides[i].name, name, sizeof(resolve_overrides[i].name))) { *address = resolve_overrides[i].address; found = true; }
    sys_arch_unprotect(f);
    return found;
}
int net_resolve(struct process *p, const char *name, uint32_t *address, int *status)
{
    if (!dns_name(name)) return -EINVAL;
    char qualified[254], domain[128]; bool dot = false;
    for (const char *s = name; *s; s++) if (*s == '.') dot = true;
    if (!dot) {
        net_stack_search_domain(domain);
        if (domain[0]) {
            size_t n = strlen(name), d = strlen(domain);
            if (n+1+d >= sizeof(qualified)) return -EINVAL;
            memcpy(qualified, name, n); qualified[n++] = '.'; memcpy(qualified+n, domain, d+1); name = qualified;
        }
    }
    if (resolve_overridden(name, address)) { *status = 0; return 0; }
    struct dns_request *r = NULL; sys_prot_t f = sys_arch_protect();
    for (unsigned i = 0; i < CIUKI_DNS_MAX; i++) if (!lookups[i].used) { r = &lookups[i]; memset(r, 0, sizeof(*r)); r->used = true; break; }
    sys_arch_unprotect(f);
    if (!r) { *status = 2; *address = 0; return 0; }
    memcpy(r->name, name, strlen(name) + 1); r->generation = resolver_generation; r->started = cu_now();
    struct proc_thread *t = proc_thread_for(g_current);
    struct dns_waiter w = { r, t ? t->cleanup : NULL, t ? t->operation : NULL };
    struct cu_waiter waiter; cu_waiter_init(&waiter);
    f = sys_arch_protect(); r->wake = &waiter; sys_arch_unprotect(f);
    if (t) { t->cleanup = dns_abandon; t->operation = &w; }
    int result = 0;
    if (tcpip_try_callback(dns_start, r) != ERR_OK) { f = sys_arch_protect(); r->wake = NULL; r->used = false; sys_arch_unprotect(f); result = -ENOMEM; }
    else {
        uint64_t end = cu_now() + RESOLVE_DEADLINE_MS;
        for (;;) {
            f = sys_arch_protect();
            if (r->done) {
                *status = r->generation == resolver_generation ? r->status : 3;
                *address = *status ? 0 : r->address;
                r->wake = NULL; r->used = false; sys_arch_unprotect(f); break;
            }
            if (interrupted(p) || cu_now() >= end) {
                result = interrupted(p) ? -EINTR : 0; *status = 2; *address = 0;
                r->wake = NULL; r->abandoned = true; sys_arch_unprotect(f); break;
            }
            sys_arch_unprotect(f);
            /* fx-pollherd round 2: its own wait (dns_done), the same 1 ms
             * bound for signals and the deadline. */
            cu_waiter_wait(&waiter, dns_answered, r, cu_now() + 1);
        }
    }
    if (t) { t->cleanup = w.outer; t->operation = w.value; }
    cu_waiter_free(&waiter);
    return result;
}
/* Async v2 shares the four DNS callback slots with synchronous v1. A token
 * never aliases a late callback: abandoned storage stays live until dns_done. */
static uint32_t dns_token;
void net_resolve_process_exit(struct process *p)
{
    sys_prot_t f=sys_arch_protect();
    for(unsigned i=0;i<CIUKI_DNS_MAX;i++)if(lookups[i].used && lookups[i].owner==p->pid) {
        lookups[i].abandoned=true;lookups[i].token=0;
        if(lookups[i].done)lookups[i].used=false;
    }
    sys_arch_unprotect(f);
}
int net_resolve_query(struct process *p,struct ciuki_resolve_query *q,const char *name)
{
    if(q->action<CIUKI_RESOLVE_START || q->action>CIUKI_RESOLVE_CANCEL)return -EINVAL;
    if(q->action==CIUKI_RESOLVE_START) {
        if(!workers_ready)return -ENETDOWN;
        if(!name || !dns_name(name))return -EINVAL;
        char qualified[254],domain[128];bool dot=false;
        for(const char *s=name;*s;s++)if(*s=='.')dot=true;
        if(!dot) {
            net_stack_search_domain(domain);
            if(domain[0]) {
                size_t n=strlen(name),d=strlen(domain);
                if(n+1+d>=sizeof(qualified))return -EINVAL;
                memcpy(qualified,name,n);qualified[n++]='.';memcpy(qualified+n,domain,d+1);name=qualified;
            }
        }
        struct dns_request *r=NULL;sys_prot_t f=sys_arch_protect();
        if(dns_token!=UINT32_MAX)for(unsigned i=0;i<CIUKI_DNS_MAX;i++)if(!lookups[i].used) {
            r=&lookups[i];memset(r,0,sizeof(*r));r->used=true;
            r->owner=p->pid;r->token=++dns_token;r->generation=resolver_generation;r->started=cu_now();
            memcpy(r->name,name,strlen(name)+1);break;
        }
        sys_arch_unprotect(f);if(!r)return -EAGAIN;
        q->token=r->token;q->address=0;q->status=4;
        if(resolve_overridden(name,&r->address)) { r->status=0;r->done=true; }
        else if(tcpip_try_callback(dns_start,r)!=ERR_OK) { r->used=false;return -ENOMEM; }
        return 0;
    }
    sys_prot_t f=sys_arch_protect();struct dns_request *r=NULL;
    for(unsigned i=0;i<CIUKI_DNS_MAX;i++)if(lookups[i].used && q->token &&
        lookups[i].token==q->token && lookups[i].owner==p->pid) { r=&lookups[i];break; }
    if(!r) { sys_arch_unprotect(f);return -EINVAL; }
    q->address=0;q->status=4;
    if(q->action==CIUKI_RESOLVE_CANCEL || (!r->done && cu_now()-r->started>=RESOLVE_DEADLINE_MS)) {
        q->status=2;r->token=0;r->abandoned=true;if(r->done)r->used=false;
    } else if(r->done) {
        q->status=r->generation==resolver_generation?r->status:3;
        q->address=q->status?0:r->address;r->used=false;
    }
    sys_arch_unprotect(f);return 0;
}
unsigned cu_socket_bytes(void) { return CIUKI_SOCKET_MAX*sizeof(*sockets) + sizeof(lookups); }
unsigned cu_socket_object_bytes(void) { return sizeof(struct socket_object); }
unsigned cu_request_bytes(void) { return sizeof(struct request); }
#ifdef LWIP_HOST
#include <stdio.h>
struct netconn *cu_socket_test_conn(struct process *p, int fd)
{
    int e; struct socket_object *s = lookup(p, fd, &e); return s ? s->conn : NULL;
}
bool cu_socket_test_control_pending(struct process *p, int fd)
{
    sys_prot_t f = sys_arch_protect(); int e; struct socket_object *s = lookup(p, fd, &e);
    bool pending = s && (s->control || s->shut != s->control_shut);
    sys_arch_unprotect(f); return pending;
}
/* fx-pollherd regression test (tests/host/lwip/netsurf_poll.inc): the poll
 * call entries on every socket slot's head, used or free. None may remain
 * once every poll() has returned (poll_free removes them before the
 * caller's frame goes). Blocking-call entries (struct request) are not
 * counted. */
unsigned cu_socket_poll_entries(void)
{
    unsigned n = 0; sys_prot_t f = sys_arch_protect();
    for (unsigned i = 0; sockets && i < CIUKI_SOCKET_MAX; i++)
        for (struct poll_entry *e = sockets[i].poll.first; e; e = e->next) n += e->table->wake == poll_table_wake;
    sys_arch_unprotect(f); return n;
}
void cu_socket_dump(void)
{
    sys_prot_t f = sys_arch_protect();
    for (unsigned i = 0; sockets && i < CIUKI_SOCKET_MAX; i++) if (sockets[i].used) {
        struct socket_object *s = &sockets[i];
        fprintf(stderr, "socket %u refs=%u holds=%u active=%u watchers=%u close=%u control=%u error=%d conn=%p\n",
            i, s->references, s->holds, s->active, s->watchers, s->closing, s->control, s->error, (void *)s->conn);
    }
    sys_arch_unprotect(f);
}
#endif
