/* SNTPv4 leaf client. Raw UDP/DNS calls only from tcpip_thread; the
 * mailbox never contains pbufs or user pointers. RFC 4330/5905.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "lwip/udp.h"
#include "lwip/dns.h"
#include "lwip/netif.h"
#include "lwip/sys.h"
#include <ciuki/kernel.h>
#include <ciuki/sntp.h>
#define WEEK 604800000ULL
#define RETRY 3600000ULL
#define TIMEOUT 10000ULL
extern uint64_t cu_now(void);
extern int net_stack_random_id(uint8_t[16]) __attribute__((weak));
static struct ciuki_sntp state;
static char configured[128];
static bool enabled, changed, manual, network, was_network, blocked, sample_ready, applying;
static uint32_t generation, serial;
static unsigned phase; /* 0 idle, 1 DNS, 2 UDP */
static uint64_t due, deadline, earliest, interval = WEEK;
static int64_t sent_utc, pending_offset;
static uint64_t sent_tick;
static uint8_t stamp[8];
static ip_addr_t peer;
static struct udp_pcb *pcb;
/* Core-owned fields above are never read by another task. Publish a small
 * coherent status under sys_arch_protect for the service/control callers. */
static bool retry_requested;
static uint64_t public_earliest;
static bool public_blocked;
static void publish(void)
{
    sys_prot_t f = sys_arch_protect();
    state.flags = (network ? CIUKI_SNTP_NETWORK : 0) |
        (phase || applying ? CIUKI_SNTP_PENDING : 0);
    state.next_poll_ms = blocked ? 0 : due;
    public_earliest = earliest; public_blocked = blocked;
    sys_arch_unprotect(f);
}

void sntp_transport_configure(const char *server, bool on)
{
    sys_prot_t f = sys_arch_protect();
    if (strcmp(configured, server) || enabled != on) {
        memcpy(configured, server, strlen(server) + 1); enabled = on; changed = true;
    }
    sys_arch_unprotect(f);
}
int sntp_transport_update(void)
{
    sys_prot_t f = sys_arch_protect();
    int e = !(state.flags & CIUKI_SNTP_NETWORK) ? -ENETDOWN : !enabled ? -EINVAL : public_blocked ? -EACCES :
        (state.flags & CIUKI_SNTP_PENDING) || manual || cu_now() < public_earliest ? -EBUSY : 0;
    if (!e) manual = true;
    sys_arch_unprotect(f); return e;
}
void sntp_transport_snapshot(struct ciuki_sntp *q)
{
    sys_prot_t f = sys_arch_protect();
    *q = state; q->version = CIUKI_SNTP_VERSION; q->size = sizeof(*q);
    q->flags |= (enabled ? CIUKI_SNTP_ENABLED : 0) | (manual ? CIUKI_SNTP_PENDING : 0);
    memcpy(q->server, configured, sizeof(q->server));
    sys_arch_unprotect(f);
}
bool sntp_transport_sample(int64_t *offset)
{
    sys_prot_t f = sys_arch_protect(); bool ready = sample_ready;
    if (ready) { *offset = pending_offset; sample_ready = false; }
    sys_arch_unprotect(f); return ready;
}
void sntp_transport_complete(uint32_t result, int error, int64_t utc)
{
    sys_prot_t f = sys_arch_protect();
    state.result = result; state.error = error;
    if (!error && utc > 0) state.last_utc = utc;
    if (applying) state.flags &= ~CIUKI_SNTP_PENDING;
    applying = false;
    if (error) retry_requested = true;
    char name[128]; memcpy(name, configured, sizeof(name)); int64_t offset = state.offset_ms;
    sys_arch_unprotect(f);
    static const char *const names[] = {"idle","waiting","slew","step","kod","timeout","invalid","dns","io"};
    klog("[time] sntp server=%s offset_ms=%lld result=%s error=%d", name, (long long)offset,
         result < sizeof(names)/sizeof(names[0]) ? names[result] : "unknown", error);
}
static void close_request(void)
{
    if (pcb) { udp_remove(pcb); pcb = NULL; }
    phase = 0; generation++;
}
static void finish(uint32_t result, uint64_t delay)
{
    close_request(); due = cu_now() + delay;
    sntp_transport_complete(result, 0, 0); publish();
}
static uint32_t read32(const uint8_t *b)
{ return (uint32_t)b[0]<<24 | (uint32_t)b[1]<<16 | (uint32_t)b[2]<<8 | b[3]; }
static void write32(uint8_t *b, uint32_t n)
{ b[0]=(uint8_t)(n>>24); b[1]=(uint8_t)(n>>16); b[2]=(uint8_t)(n>>8); b[3]=(uint8_t)n; }
static int64_t decode(const uint8_t *b, int64_t around)
{
    int64_t sec = (int64_t)read32(b) - 2208988800LL;
    int64_t anchor = around / 1000;
    if (sec - anchor < -2147483648LL) sec += 4294967296LL;
    else if (sec - anchor > 2147483647LL) sec -= 4294967296LL;
    return sec * 1000 + (int64_t)(((uint64_t)read32(b+4) * 1000) >> 32);
}
static void received(void *arg, struct udp_pcb *u, struct pbuf *p, const ip_addr_t *from, u16_t port)
{
    (void)arg; (void)u;
    uint8_t b[48];
    if (!p) return;
    bool ok = phase == 2 && port == 123 && ip_addr_cmp(from, &peer) && p->tot_len >= 48 &&
        pbuf_copy_partial(p, b, sizeof(b), 0) == sizeof(b);
    pbuf_free(p);
    sys_prot_t guard = sys_arch_protect(); bool cancelled = changed || !enabled; sys_arch_unprotect(guard);
    if (!ok || cancelled || memcmp(b+24, stamp, 8)) return;
    if ((b[0]&7) != 4 || ((b[0]>>3)&7) != 4) { finish(CIUKI_SNTP_INVALID, RETRY); return; }
    if (!b[1]) {
        if (!memcmp(b+12,"DENY",4) || !memcmp(b+12,"RSTR",4)) blocked = true;
        if (!memcmp(b+12,"RATE",4)) {
            if (interval < WEEK * 64) interval *= 2;
            earliest = cu_now() + interval;
        }
        finish(CIUKI_SNTP_KOD, interval); return;
    }
    int64_t t4 = sntp_utc_ms(), t2 = decode(b+32, sent_utc), t3 = decode(b+40, sent_utc);
    int64_t elapsed = (int64_t)(cu_now() - sent_tick);
    int64_t rtt = t4 - sent_utc - (t3 - t2);
    if ((b[0]>>6) == 3 || b[1] > 15 || (!read32(b+32) && !read32(b+36)) ||
        (!read32(b+40) && !read32(b+44)) || t3 < t2 || rtt < -2 || rtt > 10000 ||
        t4 - sent_utc < elapsed - 20 || t4 - sent_utc > elapsed + 20 ||
        t2 < 315532800000LL || t3 > 3471292799999LL) {
        finish(CIUKI_SNTP_INVALID, RETRY); return;
    }
    int64_t offset = ((t2 - sent_utc) + (t3 - t4)) / 2;
    close_request(); due = cu_now() + interval;
    sys_prot_t f = sys_arch_protect();
    state.offset_ms = pending_offset = offset; sample_ready = applying = true;
    sys_arch_unprotect(f); publish();
}
static void resolved(const char *name, const ip_addr_t *address, void *arg)
{
    (void)name;
    sys_prot_t guard = sys_arch_protect(); bool cancelled = changed || !enabled; sys_arch_unprotect(guard);
    if (phase != 1 || cancelled || (uint32_t)(uintptr_t)arg != generation) return;
    if (!address || !IP_IS_V4(address) || !network) { finish(CIUKI_SNTP_DNS, RETRY); return; }
    peer = *address; pcb = udp_new();
    if (!pcb || udp_bind(pcb, IP4_ADDR_ANY, 0) != ERR_OK) { finish(CIUKI_SNTP_IO, RETRY); return; }
    udp_recv(pcb, received, NULL);
    uint8_t b[48] = {0}; b[0] = 0x23;
    sent_utc = sntp_utc_ms(); sent_tick = cu_now();
    if (sent_utc < 0 || sent_utc > 3471292799999LL) { finish(CIUKI_SNTP_INVALID, RETRY); return; }
    write32(b+40, (uint32_t)(sent_utc/1000 + 2208988800LL));
    uint8_t random[16] = {0};
    if (net_stack_random_id) (void)net_stack_random_id(random);
    uint32_t fraction = (uint32_t)(((uint64_t)(sent_utc%1000)<<32)/1000);
    fraction = (fraction & 0xfff00000u) | ((read32(random) ^ ++serial) & 0xfffffu);
    write32(b+44, fraction); memcpy(stamp,b+40,8);
    /* Use exactly the timestamp on the wire in the four-timestamp formula. */
    sent_utc = decode(stamp, sent_utc);
    struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, sizeof(b), PBUF_RAM);
    if (!p) { finish(CIUKI_SNTP_IO, RETRY); return; }
    memcpy(p->payload,b,sizeof(b)); phase = 2; deadline = cu_now() + TIMEOUT; publish();
    err_t e = udp_sendto(pcb,p,&peer,123); pbuf_free(p);
    if (e != ERR_OK) finish(CIUKI_SNTP_IO, RETRY);
}
void sntp_core_pass(void)
{
    struct netif *n = netif_default;
    bool up = n && netif_is_up(n) && netif_is_link_up(n) && !ip4_addr_isany_val(*netif_ip4_addr(n));
    char server[128];
    sys_prot_t f = sys_arch_protect();
    network = up;
    bool change = changed, on = enabled, request = manual, in_apply = applying, retry = retry_requested;
    retry_requested = false;
    changed = manual = false; memcpy(server, configured, sizeof(server));
    sys_arch_unprotect(f);
    if (change) {
        bool different = strcmp(state.server, server) != 0;
        close_request(); due = 0;
        if (different) { blocked = false; interval = WEEK; earliest = 0; }
        sys_prot_t lock = sys_arch_protect(); memcpy(state.server, server, sizeof(server)); sys_arch_unprotect(lock);
    }
    if (!up || !on) { close_request(); was_network = false; publish(); return; }
    uint64_t now = cu_now();
    if (retry) due = now + RETRY;
    if (!was_network) { if (!blocked && now >= earliest) due = now; was_network = true; }
    if (phase && now >= deadline) { finish(CIUKI_SNTP_TIMEOUT, RETRY); return; }
    if (blocked || phase || in_apply || now < earliest || (!request && now < due)) { publish(); return; }
    earliest = now + 15000; phase = 1; generation++; deadline = now + TIMEOUT;
    sys_prot_t g = sys_arch_protect(); state.result = CIUKI_SNTP_WAITING; state.error = 0; state.offset_ms = 0; sys_arch_unprotect(g);
    publish();
    ip_addr_t address;
    err_t e = dns_gethostbyname(server,&address,resolved,(void *)(uintptr_t)generation);
    if (e == ERR_OK) resolved(server,&address,(void *)(uintptr_t)generation);
    else if (e != ERR_INPROGRESS) finish(CIUKI_SNTP_DNS, RETRY);
}
