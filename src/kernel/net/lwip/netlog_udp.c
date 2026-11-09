/* fx-ota netlog: the TCP/IP core thread's sender. Raw UDP API only on the
 * core (lwIP NO_SYS=0 without core locking: raw calls belong to
 * tcpip_thread). A pass runs from the 250 ms stack watch and from one
 * preallocated message posted by the NIC worker after it drained frames;
 * it sends at most NETLOG_PASS_RECORDS datagrams and stops at the first
 * full hand-off queue (ERR_MEM), leaving the record queued. Records are
 * never sent before the next hop is in the ARP table, so the replay is not
 * eaten by lwIP's two-packet ARP queue. See docs/design/ciukios-update.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "lwip/tcpip.h"
#include "lwip/udp.h"
#include "lwip/netif.h"
#include "lwip/etharp.h"
#include "lwip/ip4.h"
#include "lwip/pbuf.h"
#include <ciuki/netlog.h>
#include <ciuki/kernel.h>
#ifndef LWIP_HOST
#include <ciuki/clock.h>
#include <ciuki/cpu.h>
#include <ciuki/blackbox.h>
#pragma weak blackbox_replay
#endif
#ifndef CIUKI_BUILD_ID
#define CIUKI_BUILD_ID "unknown"
#endif
int net_stack_netif_port(const struct netif *);
int net_stack_random_id(uint8_t[16]);
uint64_t cu_now(void);
void cu_sleep(unsigned);

static struct udp_pcb *pcb;
static struct tcpip_callback_msg *kick_message;
static bool kick_pending, final_pending, hello_sent, prev_done, started, offlink_recorded;
static uint64_t arp_at, stat_at, stat_quiet_at;
static size_t prev_at;
static struct netlog_stats last;
static char message[NETLOG_DATAGRAM_MAX + 1];
/* The queue's record, and the hello / previous-boot line built at send
 * time: kept (with their sequence ids) until the hand-off queue takes them. */
static struct netlog_record record, hello, prev;
static bool hello_ready, prev_ready;

/* Host harness: the previous boot's black box. */
#ifdef LWIP_HOST
const char *(*netlog_host_replay)(size_t *);
bool netlog_host_interrupts_off;
static const char *previous(size_t *n) { if (netlog_host_replay) return netlog_host_replay(n); *n = 0; return 0; }
#else
static const char *previous(size_t *n) { if (blackbox_replay) return blackbox_replay(n); *n = 0; return 0; }
#endif

static const char *dotted(uint32_t a, char out[16])
{
    const uint8_t *b = (const uint8_t *)&a; char *p = out;
    for (unsigned i = 0; i < 4; i++) {
        unsigned v = b[i];
        if (v >= 100) *p++ = (char)('0' + v / 100);
        if (v >= 10) *p++ = (char)('0' + v / 10 % 10);
        *p++ = (char)('0' + v % 10);
        *p++ = i < 3 ? '.' : 0;
    }
    return out;
}
static int64_t utc_base(void)
{
#ifndef LWIP_HOST
    struct clock_seed seed; file_clock_snapshot(&seed);
    if (seed.valid && seed.utc > 0) return seed.utc * 1000 - (int64_t)seed.tick;
#endif
    return -1;
}
/* Core thread: the route to the collector, or false while it is unusable.
 * Unicast waits for a stable ARP entry of the collector (re-queried once a
 * second); broadcast needs none. */
static bool route_ready(const struct netlog_config *c, struct netif **out, struct netlog_route *r)
{
    struct netif *n = netif_default;
    if (!n || n->name[0] != 'e' || n->name[1] != 'n' || !netif_is_up(n) || !netif_is_link_up(n) ||
        ip4_addr_isany_val(*netif_ip4_addr(n))) return false;
    int index = net_stack_netif_port(n);
    if (index < 0) return false;
    *r = (struct netlog_route){ .valid = true, .index = (unsigned)index, .src_ip = ip4_addr_get_u32(netif_ip4_addr(n)),
        .src_port = c->port, .dst_port = c->port, .utc_ms_base = utc_base() };
    memcpy(r->src_mac, n->hwaddr, 6);
    const char *host = netif_get_hostname(n);
    for (unsigned i = 0; host && host[i] && i + 1 < sizeof(r->hostname); i++) r->hostname[i] = host[i];
    if (c->mode == NETLOG_BROADCAST) {
        r->dst_ip = 0xffffffffu; memset(r->dst_mac, 0xff, 6);
    } else {
        ip4_addr_t dest = { c->address };
        /* Review L4: the subnet test alone trusts the netmask (a /0 or a
         * proxy-ARP router reaches beyond the LAN): the collector must also
         * be a private (RFC 1918) or link-local address. */
        if (!netlog_lan_address(c->address)) return false;
        /* The log never leaves the local network: an off-link collector
         * (one behind the default gateway) is refused, recorded once. */
        if (!ip4_addr_net_eq(&dest, netif_ip4_addr(n), netif_ip4_netmask(n))) {
            if (!offlink_recorded) {
                char ip[16]; offlink_recorded = true;
                klog("[netlog] refused collector=%s reason=off_link", dotted(c->address, ip));
            }
            return false;
        }
        struct eth_addr *mac; const ip4_addr_t *found;
        if (etharp_find_addr(n, &dest, &mac, &found) < 0) {
            uint64_t now = cu_now();
            if (now >= arp_at) { arp_at = now + NETLOG_ARP_RETRY_MS; (void)etharp_query(n, &dest, NULL); }
            return false;
        }
        r->dst_ip = c->address; memcpy(r->dst_mac, mac->addr, 6);
    }
    if (pcb && pcb->local_port) r->src_port = pcb->local_port;
    *out = n; return true;
}
static err_t send(struct netif *n, const struct netlog_config *c, const struct netlog_route *r,
                  const struct netlog_record *rec)
{
    struct netlog_origin o = { r->hostname, netlog_boot_id(), r->utc_ms_base };
    size_t bytes = netlog_format(message, sizeof(message), &o, rec);
    if (!bytes) return ERR_VAL;
    struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)bytes, PBUF_RAM);
    if (!p) return ERR_MEM;
    memcpy(p->payload, message, bytes);
    ip_addr_t dest; ip_addr_set_ip4_u32_val(dest, r->dst_ip);
    err_t e = udp_sendto_if(pcb, p, &dest, c->port, n);
    pbuf_free(p);
    if (e == ERR_OK) netlog_note_sent(bytes);
    return e;
}
static void hello_record(const struct netlog_config *c, uint32_t replay)
{
    char id[NETLOG_ID_MAX + 1], b[NETLOG_ID_MAX + 1], ip[16]; uint32_t boots;
    netlog_identity(id, b, &boots);
    struct netlog_stats s; netlog_snapshot(&s);
    size_t prev = 0; (void)previous(&prev);
    hello = (struct netlog_record){ .seq = netlog_next_seq(), .kind = NETLOG_HELLO };
    memcpy(hello.app, "netlog", 7);
    int n = ksnprintf(hello.text, sizeof(hello.text),
        "[netlog] hello boot_id=%s build=%s boots=%u identity=%s base=%s collector=%s port=%u queued=%u dropped=%llu prevboot=%u replay=%u",
        netlog_boot_id(), CIUKI_BUILD_ID, boots, id[0] ? id : "none", b[0] ? b : "none",
        c->mode == NETLOG_BROADCAST ? "broadcast" : dotted(c->address, ip), c->port, s.queued,
        (unsigned long long)s.dropped, (unsigned)prev, replay);
    hello.length = (uint16_t)(n < 0 ? 0 : (size_t)n < sizeof(hello.text) ? (size_t)n : sizeof(hello.text) - 1);
    hello.uptime_ms = (uint32_t)cu_now();
}
/* The next line of the previous boot's black box (crash evidence that the
 * panic path could not send), or false at its end. */
static bool previous_line(void)
{
    size_t total; const char *s = previous(&total);
    if (s && !prev_at && total > NETLOG_PREVBOOT_BYTES) {
        prev_at = total - NETLOG_PREVBOOT_BYTES;
        while (prev_at < total && s[prev_at - 1] != '\n') prev_at++;
    }
    while (s && prev_at < total) {
        size_t end = prev_at; while (end < total && s[end] != '\n') end++;
        size_t n = end - prev_at; const char *line = s + prev_at;
        prev_at = end < total ? end + 1 : end;
        if (n && line[n - 1] == '\r') n--;
        if (!n) continue;
        if (n > NETLOG_RECORD_MAX) n = NETLOG_RECORD_MAX;
        prev = (struct netlog_record){ .seq = netlog_next_seq(), .kind = NETLOG_PREVBOOT, .length = (uint16_t)n };
        memcpy(prev.app, "kernel", 7); memcpy(prev.text, line, n);
        return true;
    }
    return false;
}
static void statistics(uint64_t now, bool force)
{
    struct netlog_stats s; netlog_snapshot(&s);
    bool changed = s.sent != last.sent || s.dropped != last.dropped || s.errors != last.errors;
    if (!force && (now < stat_at || (!changed && now < stat_quiet_at))) return;
    stat_at = now + NETLOG_STAT_MS; stat_quiet_at = now + NETLOG_STAT_QUIET_MS; last = s;
    char id[NETLOG_ID_MAX + 1], b[NETLOG_ID_MAX + 1]; uint32_t boots; netlog_identity(id, b, &boots);
    klog("[netlog] sent=%llu dropped=%llu queued=%u errors=%llu bytes=%llu boot_id=%s boots=%u identity=%s base=%s",
         (unsigned long long)s.sent, (unsigned long long)s.dropped, s.queued, (unsigned long long)s.errors,
         (unsigned long long)s.bytes_sent, netlog_boot_id(), boots, id[0] ? id : "none", b[0] ? b : "none");
}
static void kicked(void *unused)
{
    (void)unused;
    sys_prot_t f = sys_arch_protect(); kick_pending = false; bool last = final_pending; final_pending = false;
    sys_arch_unprotect(f);
    if (last) statistics(cu_now(), true);
    netlog_core_pass();
}
static void post(bool last)
{
    sys_prot_t f = sys_arch_protect();
    if (last) final_pending = true;
    bool go = !kick_pending; if (go) kick_pending = true;
    sys_arch_unprotect(f);
    if (go && tcpip_callbackmsg_trycallback(kick_message) != ERR_OK) {
        f = sys_arch_protect(); kick_pending = false; sys_arch_unprotect(f);
    }
}
void netlog_core_pass(void)
{
    struct netlog_config c;
    if (!netlog_config_get(&c)) return;
    if (!started) {
        pcb = udp_new();
        if (!pcb) return;
        ip_set_option(pcb, SOF_BROADCAST);
        /* Fixed source port, like netconsole's src-port: the collector's
         * own port, unless taken (then lwIP picks one at the first send). */
        (void)udp_bind(pcb, IP4_ADDR_ANY, c.port);
        kick_message = tcpip_callbackmsg_new(kicked, NULL);
        uint8_t id[16]; char hex[17]; static const char digits[] = "0123456789abcdef";
        if (net_stack_random_id(id)) memset(id, 0, sizeof(id));
        for (unsigned i = 0; i < 8; i++) { hex[i * 2] = digits[id[i] >> 4]; hex[i * 2 + 1] = digits[id[i] & 15]; }
        hex[16] = 0; netlog_set_boot_id(hex);
        started = true;
    }
    struct netif *n = NULL; struct netlog_route r;
    if (!route_ready(&c, &n, &r)) {
        struct netlog_route old; netlog_get_route(&old);
        if (old.valid) { old.valid = false; netlog_set_route(&old); }
        hello_sent = false;   /* a new hello after the network comes back */
        return;
    }
    netlog_set_route(&r);
    uint64_t now = cu_now();
    unsigned budget = NETLOG_PASS_RECORDS; err_t e = ERR_OK;
    if (!hello_sent) {
        struct netlog_stats s; netlog_snapshot(&s);
        if (!hello_ready) { hello_record(&c, s.queued); hello_ready = true; }
        e = send(n, &c, &r, &hello);
        if (e == ERR_MEM) return;
        hello_ready = false;
        if (e != ERR_OK) { netlog_note_error(); return; }
        hello_sent = true; budget--;
        char ip[16];
        klog("[netlog] start collector=%s port=%u boot_id=%s replay=%u dropped=%llu",
             c.mode == NETLOG_BROADCAST ? "broadcast" : dotted(c.address, ip), c.port, netlog_boot_id(),
             s.queued, (unsigned long long)s.dropped);
    }
    while (budget && !prev_done) {
        if (!prev_ready && !(prev_ready = previous_line())) { prev_done = true; break; }
        e = send(n, &c, &r, &prev);
        if (e == ERR_MEM) break;
        prev_ready = false;
        if (e != ERR_OK) netlog_note_error();
        budget--;
    }
    while (budget && e != ERR_MEM && netlog_peek(&record)) {
        e = send(n, &c, &r, &record);
        if (e == ERR_MEM) break;            /* hand-off queue full: retry later */
        if (e != ERR_OK) netlog_note_error(); /* dropped: never block the queue */
        netlog_commit(record.seq);
        budget--;
    }
    statistics(now, false);
    /* More waiting and the NIC took everything: continue after the other
     * queued core messages instead of looping here. */
    struct netlog_stats s; netlog_snapshot(&s);
    if (!budget && e == ERR_OK && s.queued) netlog_kick();
}
void netlog_kick(void)
{
    if (!kick_message) return;
    struct netlog_stats s; netlog_snapshot(&s);
    if (!s.enabled || !s.route || !s.queued) return;
    post(false);
}
/* Before shutdown/restart, task context: the final statistics record, then
 * a bounded wait while the core sends what is queued. Never waits on the
 * core itself (the preallocated message is only posted): a stuck network
 * cannot hold the shutdown longer than timeout_ms. */
int netlog_flush(uint32_t timeout_ms)
{
    struct netlog_stats s; netlog_snapshot(&s);
    if (!s.enabled || !s.route || !kick_message) return 0;
#ifndef LWIP_HOST
    /* Interrupts off (fatal-screen restart, a caller already past its
     * quiesce): no core thread runs, so the polled emergency path sends. */
    if (!(read_eflags() & 0x200)) { netlog_panic_flush(); return 0; }
#else
    if (netlog_host_interrupts_off) { netlog_panic_flush(); return 0; }
#endif
    uint64_t end = cu_now() + timeout_ms;
    post(true);
    for (;;) {
        cu_sleep(10);
        sys_prot_t f = sys_arch_protect(); bool last = final_pending; sys_arch_unprotect(f);
        netlog_snapshot(&s);
        if (!last && (!s.queued || !s.route)) return 0;
        if (cu_now() >= end) return -1;
        if (last) post(true); else netlog_kick();
    }
}
