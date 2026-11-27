/* fx-ota netlog on the real pinned stack: the collector (10.0.2.2:5514 on a
 * private /24, the synthetic server's MAC) receives the hello, the previous boot's black box,
 * then this boot's records captured before DHCP, in order; a full NIC
 * hand-off queue keeps records queued; the stack watch and the worker kick
 * both drive the sender; the shutdown flush leaves the statistics record. */
#include <ciuki/netlog.h>
#define NETLOG_SEEN 512
static char netlog_seen[NETLOG_SEEN][NETLOG_DATAGRAM_MAX + 1];
static _Atomic unsigned netlog_count;
static _Atomic bool netlog_full;
static _Atomic unsigned netlog_refused;
extern const char *(*netlog_host_replay)(size_t *);
static const char previous_boot[] = "[kernel] previous boot line\nCIUKI_TEST v=1 run=00000000 seq=000004 probe=panic event=PANIC vector=none reason=old\n";
static const char *netlog_previous(size_t *n) { *n = sizeof(previous_boot) - 1; return previous_boot; }
/* Called by the fixture's net_stack_transmit for UDP to port 5514. */
static int netlog_frame(const unsigned char *f, unsigned bytes)
{
    if (netlog_full) { netlog_refused++; return -EAGAIN; }
    CHECK(!memcmp(f, server_mac, 6) && get32(f + 30) == 0x0a000202 && get16(f + 34) == 5514);
    unsigned length = get16(f + 38) - 8; CHECK(length <= NETLOG_DATAGRAM_MAX && 42 + length <= bytes);
    unsigned i = netlog_count; CHECK(i < NETLOG_SEEN);
    memcpy(netlog_seen[i], f + 42, length); netlog_seen[i][length] = 0; netlog_count = i + 1;
    return 0;
}
/* The polled panic/restart path: the fixture is the NIC driver. */
static _Atomic unsigned emergency_frames;
int netif_emergency_transmit(unsigned index, const void *frame, unsigned length)
{ CHECK(index == 0); emergency_frames++; return netlog_frame(frame, length); }
static void netlog_pass_core(void *unused) { (void)unused; netlog_core_pass(); }
static void netlog_pass(void) { CHECK(tcpip_callback_wait(netlog_pass_core, NULL) == ERR_OK); }
static int netlog_find(unsigned from, const char *msgid, const char *text)
{
    for (unsigned i = from; i < netlog_count; i++) {
        char want[48]; snprintf(want, sizeof(want), " %s [meta ", msgid);
        if (strstr(netlog_seen[i], want) && (!text || strstr(netlog_seen[i], text))) return (int)i;
    }
    return -1;
}
static unsigned meta_seq(unsigned i) { const char *s = strstr(netlog_seen[i], "sequenceId=\""); CHECK(s); return (unsigned)atoi(s + 12); }
static void netlog_tests(void)
{
    cu_host_record = record_line; unsigned from_records = records_now();
    netlog_reset(); netlog_host_replay = netlog_previous;
    /* Early boot: records before the configuration and before the network. */
    const char *early[] = { "[init] storage done; files bootstrap\n",
        "[update] identity=1d2c3b4a base=8f2a6c1e00000000000000000000000000000000000000000000000000000000 applied=0 rollback=0\n",
        "[bootstat] bound adopt=0 previous_failed=0 failures=0 blamed=0x0 disabled=0x0 skipped=0x0 boot=7\n" };
    for (unsigned i = 0; i < 3; i++) netlog_capture(early[i], strlen(early[i]), false, false);
    static uint8_t memory[NETLOG_QUEUE_BYTES] __attribute__((aligned(4096)));
    struct netlog_config c = { NETLOG_UNICAST, 5514, PP_HTONL(0x0a000202), NETLOG_CF_SYSTEM_LOGS };
    CHECK(!netlog_configure(&c, memory, sizeof(memory)));
    netlog_capture("[net] config boot=missing fallback=dhcp\n", 41, false, false);
    /* No interface yet: nothing is sent, the records wait. */
    netlog_pass(); CHECK(!netlog_count);
    CHECK(!net_stack_attach(0, client_mac, true)); check_address(PP_HTONL(0xc0000264));
    /* 192.0.2.0/24 (TEST-NET-1) is neither RFC 1918 nor link-local: the
     * collector must be private (review L4). Move to 10.0.2.15/24 statically. */
    struct ciuki_net_control lan = { .index = 0 };
    net_config_default(&lan.config); lan.config.dhcp = 0;
    lan.config.address = PP_HTONL(0x0a00020f); lan.config.mask = PP_HTONL(0xffffff00); lan.config.gateway = PP_HTONL(0x0a000202);
    CHECK(!net_stack_config(0, CIUKI_NETCTL_SET, &lan)); check_address(PP_HTONL(0x0a00020f));
    /* First pass: the collector is not in the ARP table; only a query goes. */
    unsigned arp_before = netlog_arp;
    netlog_pass(); CHECK(!netlog_count && netlog_arp > arp_before);
    /* The hello meets a full hand-off queue: retried with the same
     * sequence id, so the collector sees no false gap. */
    netlog_full = true; unsigned refused = netlog_refused;
    uint64_t end = cu_now() + 2000;
    while (netlog_refused < refused + 2 && cu_now() < end) { netlog_pass(); cu_sleep(5); }
    CHECK(netlog_refused >= refused + 2 && !netlog_count);
    netlog_full = false;
    end = cu_now() + 2000;
    while (netlog_count < 7 && cu_now() < end) { netlog_pass(); cu_sleep(5); }
    CHECK(netlog_count >= 7);
    CHECK(netlog_find(0, "hello", "identity=1d2c3b4a base=8f2a6c1e") == 0 && strstr(netlog_seen[0], "boots=7"));
    CHECK(!strncmp(netlog_seen[0], "<45>1 - ciukios netlog ", 23));
    const char *procid = netlog_boot_id(); CHECK(strlen(procid) == 16 && strstr(netlog_seen[0], procid));
    CHECK(netlog_find(1, "prevboot", "[kernel] previous boot line") == 1 && netlog_find(2, "prevboot", "reason=old") == 2);
    CHECK(netlog_find(3, "klog", "[init] storage done") == 3 && netlog_find(4, "klog", "[update] identity=") == 4 &&
          netlog_find(5, "klog", "[bootstat] bound") == 5 && netlog_find(6, "klog", "[net] config boot=") == 6);
    for (unsigned i = 4; i < 7; i++) CHECK(meta_seq(i) == meta_seq(i - 1) + 1);
    CHECK(find_record(from_records, "[netlog] start ", "collector=10.0.2.2 port=5514") >= 0);
    struct netlog_route r; netlog_get_route(&r);
    CHECK(r.valid && r.index == 0 && !memcmp(r.dst_mac, server_mac, 6) && !memcmp(r.src_mac, client_mac, 6) &&
          r.dst_ip == PP_HTONL(0x0a000202) && r.src_ip == PP_HTONL(0x0a00020f) && !strcmp(r.hostname, "ciukios"));
    /* A full NIC hand-off queue: nothing is lost or counted as an error. */
    unsigned seen = netlog_count; netlog_full = true;
    for (unsigned i = 0; i < 40; i++) { char line[64]; int n = snprintf(line, sizeof(line), "[t] burst %u\n", i); netlog_capture(line, (size_t)n, true, false); }
    netlog_pass(); CHECK(netlog_count == seen && netlog_refused);
    struct netlog_stats s; netlog_snapshot(&s); CHECK(s.queued == 40 && !s.errors && !s.dropped);
    netlog_full = false;
    /* The worker's kick drains the rest in bounded passes (16 a pass). */
    netlog_kick(); end = cu_now() + 2000;
    while (netlog_count < seen + 40 && cu_now() < end) cu_sleep(2);
    CHECK(netlog_count == seen + 40);
    for (unsigned i = 0; i < 40; i++) { char want[32]; snprintf(want, sizeof(want), "[t] burst %u", i);
        CHECK(netlog_find(seen + i, "ring", want) == (int)(seen + i)); }
    /* The stack's own 250 ms watch pass sends too. */
    netlog_capture("[t] via watch\n", 14, false, false);
    cu_sleep(260); watch_pass();
    CHECK(netlog_find(seen + 40, "klog", "[t] via watch") >= 0);
    /* Shutdown: the statistics record and an empty queue within the bound. */
    netlog_capture("[t] last words\n", 15, false, false);
    CHECK(!netlog_flush(1000));
    CHECK(netlog_find(seen + 41, "klog", "[t] last words") >= 0);
    int stat = find_record(from_records, "[netlog] sent=", "boot_id=");
    CHECK(stat >= 0 && strstr(records[stat], "identity=1d2c3b4a") && strstr(records[stat], "boots=7"));
    netlog_snapshot(&s); CHECK(!s.queued && !s.dropped && !s.errors && s.sent == netlog_count);
    /* Every sequence id from 1 to the highest arrived exactly once. */
    static unsigned char hit[4096]; unsigned top = 0;
    for (unsigned i = 0; i < netlog_count; i++) { unsigned q = meta_seq(i); CHECK(q && q < sizeof(hit) && !hit[q]); hit[q] = 1; if (q > top) top = q; }
    for (unsigned q = 1; q <= top; q++) CHECK(hit[q]);
    /* Review L5: the restart paths with interrupts off (fatal screen, the
     * update lane's apply before kernel_reboot) still send, by polled
     * transmit through the route the core published. */
    extern bool netlog_host_interrupts_off;
    netlog_capture("[t] restart with interrupts off\n", 32, false, false);
    unsigned polled_from = netlog_count; netlog_host_interrupts_off = true;
    CHECK(!netlog_flush(1000)); netlog_host_interrupts_off = false;
    CHECK(netlog_find(polled_from, "klog", "[t] restart with interrupts off") >= 0 && emergency_frames);
    /* An off-link private collector (behind the gateway) is refused: the
     * log never leaves the local network. */
    struct netlog_config far = { NETLOG_UNICAST, 5514, PP_HTONL(0xc0a80507), 0 };
    CHECK(!netlog_configure(&far, 0, 0)); unsigned before = netlog_count;
    netlog_capture("[t] must stay local\n", 20, false, false);
    netlog_pass(); netlog_pass();
    CHECK(netlog_count == before && find_record(from_records, "[netlog] refused ", "reason=off_link") >= 0);
    netlog_get_route(&r); CHECK(!r.valid);
    netlog_host_replay = NULL; cu_host_record = NULL;
    printf("PASS fx-ota netlog real stack: ARP-gated start, hello+prevboot+replay in order, %u datagrams, backpressure kept, kick/watch/flush\n", netlog_count);
}
