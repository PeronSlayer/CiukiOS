#include "boot_buffers_fixture.h"
/* fx-ota netlog core: queue, settings, RFC 5424 format, framing, panic path.
 * Build: clang -DNETLOG_HOST ... tests/host/netlog_test.c src/kernel/core/netlog.c
 * `--emit` prints sample datagrams for tests/host/test_netlog_recv.py.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/netlog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL netlog %d: %s\n", __LINE__, #c); exit(1); } } while (0)
extern uint32_t netlog_host_now;
void netlog_host_set_seq(uint32_t);

/* Captured text by sequence number, for order and content checks. */
#define MAXSEQ 200000u
static char *expected[MAXSEQ];
static uint32_t captured_seq;
static void cap(const char *s)
{
    netlog_capture(s, strlen(s), false, false);
    struct netlog_stats st; netlog_snapshot(&st);
    captured_seq++;
    CHECK(captured_seq < MAXSEQ);
    free(expected[captured_seq]); expected[captured_seq] = strdup(s);
    size_t n = strlen(expected[captured_seq]);
    if (n && expected[captured_seq][n - 1] == '\n') expected[captured_seq][n - 1] = 0;
}
static uint64_t rng = 88172645463325252ull;
static uint32_t next_random(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)rng; }
static void line(char *out, unsigned length, uint32_t tag)
{
    int n = snprintf(out, length + 1, "[t] %u ", tag);
    for (unsigned i = (unsigned)n; i < length; i++) out[i] = (char)('a' + (tag + i) % 26);
    out[length] = 0;
}

/* Random producers and a consumer: retained records are always the newest
 * suffix, in order, intact; captured = consumed + dropped + queued. */
static void queue_model(void)
{
    netlog_reset(); captured_seq = 0;
    struct netlog_config on = { NETLOG_BROADCAST, 514, 0xffffffffu, NETLOG_CF_QEMU };
    CHECK(!netlog_configure(&on, 0, 0)); /* no memory: the early ring stays */
    uint64_t consumed = 0; uint32_t last = 0;
    char text[1100];
    for (unsigned round = 0; round < 60000; round++) {
        /* First half: the consumer keeps up (empty/wrap transitions);
         * second half: producers outrun it (drop-oldest). */
        if (round < 30000 ? next_random() % 3 != 0 : next_random() % 5 != 0) {
            line(text, 20 + next_random() % 1000, round); cap(text);
        } else {
            struct netlog_record r;
            for (unsigned k = next_random() % (round < 30000 ? 8 : 3); k-- && netlog_peek(&r);) {
                CHECK(r.seq > last);
                CHECK(r.length == strlen(expected[r.seq]) && !memcmp(r.text, expected[r.seq], r.length));
                CHECK(r.kind == NETLOG_BOOT && !strcmp(r.app, "kernel"));
                last = r.seq; netlog_commit(r.seq); consumed++;
            }
        }
        struct netlog_stats s; netlog_snapshot(&s);
        CHECK(s.captured == consumed + s.dropped + s.queued);
        CHECK(s.queued_bytes <= s.capacity && s.capacity == NETLOG_EARLY_BYTES);
    }
    char tail[64];
    for (unsigned i = 0; i < 40; i++) { line(tail, 60, i); cap(tail); }
    struct netlog_stats s; netlog_snapshot(&s);
    CHECK(s.dropped > 0);
    /* The retained records are exactly the newest ones. */
    struct netlog_record r; uint32_t first = 0, seen = 0;
    while (netlog_peek(&r)) { if (!first) first = r.seq; CHECK(r.seq == first + seen); seen++; netlog_commit(r.seq); }
    if (!(seen && first > last && first + seen - 1 == captured_seq)) fprintf(stderr, "first=%u seen=%u last=%u captured=%u\n", first, seen, last, captured_seq);
    CHECK(seen && first > last && first + seen - 1 == captured_seq);
    printf("PASS queue model: %llu captured, %llu dropped oldest, newest suffix retained in order\n",
           (unsigned long long)s.captured, (unsigned long long)s.dropped);
}

/* Early ring wrapped, then the configured queue takes every record in order. */
static void configure_moves(void)
{
    netlog_reset(); captured_seq = 0;
    char text[600];
    for (unsigned i = 0; i < 200; i++) { line(text, 500, i); cap(text); }
    struct netlog_stats s; netlog_snapshot(&s);
    CHECK(s.dropped && s.queued < 200 && !s.decided);
    uint32_t dropped = (uint32_t)s.dropped;
    void *memory = aligned_alloc(4096, NETLOG_QUEUE_BYTES);
    struct netlog_config c = { NETLOG_UNICAST, 5514, 0x0202000a, 0 };
    netlog_configure(&c, memory, NETLOG_QUEUE_BYTES);
    netlog_snapshot(&s);
    CHECK(s.enabled && s.decided && s.capacity == NETLOG_QUEUE_BYTES && s.dropped == dropped);
    for (unsigned i = 200; i < 600; i++) { line(text, 500, i); cap(text); }
    netlog_snapshot(&s);
    CHECK(s.dropped == dropped);   /* 400 more fit: 256 KiB */
    struct netlog_record r; uint32_t want = dropped + 1;
    while (netlog_peek(&r)) {
        CHECK(r.seq == want && !memcmp(r.text, expected[r.seq], r.length)); want++; netlog_commit(r.seq);
    }
    CHECK(want == 601);
    /* OFF empties the queue and stops capture (release images). */
    cap("[x] before off");
    struct netlog_config off = { NETLOG_OFF, 0, 0, 0 };
    netlog_configure(&off, 0, 0);
    netlog_capture("[x] after\n", 10, false, false);
    netlog_system_log("SCANDISK.LOG", "line\n", 5);
    CHECK(!netlog_peek(&r));
    netlog_snapshot(&s); CHECK(!s.enabled && s.decided && !s.queued);
    free(memory);
    puts("PASS configure: early records move in order into the enabled queue; OFF empties it and stops capture");
}

static void lines_and_kinds(void)
{
    netlog_reset();
    struct netlog_config c = { NETLOG_UNICAST, 514, 0x1401a8c0, NETLOG_CF_SYSTEM_LOGS };
    CHECK(!netlog_configure(&c, 0, 0));
    netlog_capture("one\r\ntwo\n\nthree", 15, true, false);
    char big[3001]; memset(big, 'x', 3000); big[3000] = '\n';
    netlog_capture(big, 3001, true, true);
    netlog_system_log("SCANDISK.LOG", "scan a\nscan b\n", 14);
    netlog_system_log("x.LOG", "", 0);
    netlog_capture("[update] identity=abc123 base=0123456789abcdef applied=1 rollback=0\n", 69, false, false);
    netlog_capture("[bootstat] bound adopt=0 previous_failed=0 failures=0 blamed=0x0 disabled=0x0 skipped=0x0 boot=417\n", 99, false, false);
    struct netlog_record r;
    const char *texts[] = { "one", "two", "three" };
    for (unsigned i = 0; i < 3; i++) {
        CHECK(netlog_peek(&r) && r.kind == NETLOG_RING && r.length == strlen(texts[i]) && !memcmp(r.text, texts[i], r.length));
        netlog_commit(r.seq);
    }
    unsigned sizes[] = { 1024, 1024, 952 };
    for (unsigned i = 0; i < 3; i++) { CHECK(netlog_peek(&r) && r.kind == NETLOG_DIAG && r.length == sizes[i]); netlog_commit(r.seq); }
    CHECK(netlog_peek(&r) && r.kind == NETLOG_SYSLOG && !strcmp(r.app, "SCANDISK") && r.length == 6 && !memcmp(r.text, "scan a", 6));
    netlog_commit(r.seq);
    CHECK(netlog_peek(&r) && !memcmp(r.text, "scan b", 6)); netlog_commit(r.seq);
    char id[NETLOG_ID_MAX + 1], b[NETLOG_ID_MAX + 1]; uint32_t boots;
    netlog_identity(id, b, &boots);
    CHECK(!strcmp(id, "abc123") && !strcmp(b, "0123456789abcdef") && boots == 417);
    puts("PASS records: one per line, CR/empty lines dropped, 1024-octet continuation, kinds, SYSTEM log app name, identity and boot counter sniffed");
}

/* fx-ota review M6/L4 (fail on d26633345): broadcast only under QEMU, a
 * collector only on a private or link-local address, SYSTEM log lines
 * (POLICY_SECRET C:\\SYSTEM\\LOGS) only to an explicit unicast collector. */
static void exposure(void)
{
    struct netlog_config c; struct netlog_record r; struct netlog_stats s;
    const char *public_file = "collector=8.8.8.8\n";
    CHECK(netlog_parse_settings(public_file, strlen(public_file), &c) == -1);
    const char *edges[] = { "collector=172.32.0.1\n", "collector=172.15.255.1\n", "collector=192.169.0.1\n",
        "collector=169.253.0.1\n", "collector=100.64.0.1\n" };
    for (unsigned i = 0; i < 5; i++) CHECK(netlog_parse_settings(edges[i], strlen(edges[i]), &c) == -1);
    const char *lan[] = { "collector=10.1.2.3\n", "collector=172.16.0.1\n", "collector=172.31.255.254\n",
        "collector=192.168.0.9\n", "collector=169.254.7.7\n" };
    for (unsigned i = 0; i < 5; i++) CHECK(!netlog_parse_settings(lan[i], strlen(lan[i]), &c) && c.mode == NETLOG_UNICAST && !c.flags);
    char options[128] = "safe=0 netlog=203.0.113.5";
    CHECK(netlog_parse_boot_option(options, sizeof(options), &c) == -1);
    /* Broadcast on hardware is refused; under QEMU it is accepted. */
    netlog_reset();
    struct netlog_config bc = { NETLOG_BROADCAST, 5514, 0xffffffffu, 0 };
    CHECK(netlog_configure(&bc, 0, 0) == NETLOG_REFUSED_BROADCAST);
    netlog_capture("[t] x\n", 6, false, false); netlog_snapshot(&s);
    CHECK(!s.enabled && s.decided && !s.queued);
    netlog_reset(); bc.flags = NETLOG_CF_QEMU;
    CHECK(netlog_configure(&bc, 0, 0) == NETLOG_ACCEPTED); netlog_snapshot(&s); CHECK(s.enabled);
    /* ...but even there the SYSTEM logs stay home. */
    netlog_system_log("SCANDISK.LOG", "secret\n", 7); CHECK(!netlog_peek(&r));
    /* A public unicast address handed to configure directly is refused too. */
    netlog_reset();
    struct netlog_config pub = { NETLOG_UNICAST, 5514, 0x08080808, NETLOG_CF_SYSTEM_LOGS };
    CHECK(netlog_configure(&pub, 0, 0) == NETLOG_REFUSED_ADDRESS); netlog_snapshot(&s); CHECK(!s.enabled);
    /* Unicast without the explicit-configuration flag (the QEMU item): kernel
     * records yes, SYSTEM log lines no. */
    netlog_reset();
    struct netlog_config qemu = { NETLOG_UNICAST, 5514, 0x0202000a, NETLOG_CF_QEMU };
    CHECK(!netlog_configure(&qemu, 0, 0));
    netlog_system_log("SFC.LOG", "secret\n", 7); CHECK(!netlog_peek(&r));
    netlog_capture("[t] kernel\n", 11, false, false); CHECK(netlog_peek(&r) && r.kind == NETLOG_BOOT);
    puts("PASS exposure: broadcast only under QEMU, RFC 1918/link-local collectors only, SYSTEM logs only to an explicit unicast collector");
}
static void settings(void)
{
    struct netlog_config c;
    const char *ok = "# trial\nenabled=1\r\ncollector=192.168.1.20\nport=5514\n";
    CHECK(!netlog_parse_settings(ok, strlen(ok), &c) && c.mode == NETLOG_UNICAST && c.port == 5514 &&
          !memcmp(&c.address, "\xc0\xa8\x01\x14", 4));
    const char *bc = "collector=broadcast\n";
    CHECK(!netlog_parse_settings(bc, strlen(bc), &c) && c.mode == NETLOG_BROADCAST && c.port == NETLOG_DEFAULT_PORT);
    const char *off = "enabled=0\n";
    CHECK(!netlog_parse_settings(off, strlen(off), &c) && c.mode == NETLOG_OFF);
    const char *bad[] = { "enabled=1\n", "collector=127.0.0.1\n", "collector=0.0.0.0\n", "collector=224.0.0.1\n",
        "collector=10.0.2.2\nport=0\n", "collector=10.0.2.2\nport=70000\n", "collector=10.0.2.2\ncollector=10.0.2.3\n",
        "collector=10.0.2.2\nverbose=1\n", "collector=10.0.2.2:514\n", "collector=10.0.2\n", "collector\n", "enabled=yes\ncollector=10.0.2.2\n" };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) CHECK(netlog_parse_settings(bad[i], strlen(bad[i]), &c) == -1);
    char options[128] = "safe=0 serial=1 netlog=10.0.2.2:6000 3d=probe";
    CHECK(netlog_parse_boot_option(options, sizeof(options), &c) == 1 && c.mode == NETLOG_UNICAST && c.port == 6000 &&
          !memcmp(&c.address, "\x0a\x00\x02\x02", 4));
    strcpy(options, "netlog=broadcast");
    CHECK(netlog_parse_boot_option(options, sizeof(options), &c) == 1 && c.mode == NETLOG_BROADCAST && c.port == 5514);
    strcpy(options, "netlog=10.0.2.2 netlog=0");
    CHECK(netlog_parse_boot_option(options, sizeof(options), &c) == 1 && c.mode == NETLOG_OFF);
    strcpy(options, "safe=0 serial=1");
    CHECK(netlog_parse_boot_option(options, sizeof(options), &c) == 0);
    strcpy(options, "netlog=nowhere");
    CHECK(netlog_parse_boot_option(options, sizeof(options), &c) == -1);
    strcpy(options, "xnetlog=10.0.2.2");
    CHECK(netlog_parse_boot_option(options, sizeof(options), &c) == 0);
    puts("PASS settings file and BOOT.CFG token grammar (netlog=0 wins; invalid values refused)");
}

static void format(void)
{
    netlog_reset();
    struct netlog_record r = { .seq = 42, .uptime_ms = 123456, .kind = NETLOG_BOOT };
    strcpy(r.app, "kernel"); strcpy(r.text, "[net] dhcp\tstate=bound \x01"); r.length = (uint16_t)strlen(r.text);
    char out[NETLOG_DATAGRAM_MAX + 1];
    /* 2026-11-09T00:00:00Z = 1794182400 s. */
    struct netlog_origin o = { "ciukios", "0123456789abcdef", 1794182400000ll - 1000 };
    size_t n = netlog_format(out, sizeof(out), &o, &r);
    const char *want = "<6>1 2026-11-09T00:02:02.456Z ciukios kernel 0123456789abcdef klog [meta sequenceId=\"42\" sysUpTime=\"12345\"] [net] dhcp state=bound ?";
    CHECK(n == strlen(want) && !strcmp(out, want));
    o.utc_ms_base = -1; o.hostname = "bad host"; r.kind = NETLOG_PANIC;
    n = netlog_format(out, sizeof(out), &o, &r);
    CHECK(!strncmp(out, "<0>1 - bad_host kernel 0123456789abcdef panic [meta", 51));
    r.kind = NETLOG_SYSLOG; strcpy(r.app, "SCANDISK"); o.hostname = 0;
    n = netlog_format(out, sizeof(out), &o, &r);
    CHECK(!strncmp(out, "<30>1 - - SCANDISK 0123456789abcdef syslog [meta", 48));
    r.kind = NETLOG_HELLO; strcpy(r.app, "netlog"); r.length = 0;
    n = netlog_format(out, sizeof(out), &o, &r);
    CHECK(!strcmp(out, "<45>1 - - netlog 0123456789abcdef hello [meta sequenceId=\"42\" sysUpTime=\"12345\"]"));
    /* The longest record still fits one Ethernet frame. */
    char host[300]; memset(host, 'h', 299); host[299] = 0;
    r.kind = NETLOG_DIAG; memset(r.text, 'y', NETLOG_RECORD_MAX); r.length = NETLOG_RECORD_MAX; r.seq = NETLOG_SEQ_MAX;
    o.hostname = host; o.utc_ms_base = 1794182400000ll;
    n = netlog_format(out, sizeof(out), &o, &r);
    CHECK(n && n <= NETLOG_DATAGRAM_MAX);
    CHECK(netlog_format(out, 64, &o, &r) == 0);
    /* RFC 5424 7.3.1: sequenceId wraps from 2147483647 to 1. */
    netlog_host_set_seq(NETLOG_SEQ_MAX);
    CHECK(netlog_next_seq() == NETLOG_SEQ_MAX && netlog_next_seq() == 1);
    puts("PASS RFC 5424: PRI/VERSION/RFC 3339 UTC/NILVALUE/PRINTUSASCII fields, meta sequenceId and sysUpTime, control bytes, <=1472 octets, sequence wrap");
}

static unsigned get16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static uint32_t sum(const uint8_t *p, size_t n, uint32_t s)
{
    for (size_t i = 0; i + 1 < n; i += 2) s += get16(p + i);
    if (n & 1) s += (uint32_t)p[n - 1] << 8;
    return s;
}
static uint16_t folded(uint32_t s) { while (s >> 16) s = (s & 0xffff) + (s >> 16); return (uint16_t)s; }
static const struct netlog_route test_route = { .valid = true, .index = 0,
    .src_mac = {2, 0, 0, 0, 0, 2}, .dst_mac = {2, 0, 0, 0, 0, 1}, .src_ip = 0x6402000a, .dst_ip = 0x0202000a,
    .src_port = 5514, .dst_port = 5514, .hostname = "ciukios", .utc_ms_base = -1 };
/* Returns the UDP payload after checking every header and checksum. */
static const uint8_t *check_frame(const uint8_t *f, size_t n, size_t *payload)
{
    CHECK(n >= 60 && !memcmp(f, test_route.dst_mac, 6) && !memcmp(f + 6, test_route.src_mac, 6) && get16(f + 12) == 0x800);
    const uint8_t *ip = f + 14, *udp = ip + 20;
    CHECK(ip[0] == 0x45 && ip[9] == 17 && get16(ip + 6) == 0x4000 && folded(sum(ip, 20, 0)) == 0xffff);
    CHECK(!memcmp(ip + 12, &test_route.src_ip, 4) && !memcmp(ip + 16, &test_route.dst_ip, 4));
    size_t total = get16(ip + 2), length = get16(udp + 4);
    CHECK(total == 20 + length && 14 + total <= n && get16(udp) == 5514 && get16(udp + 2) == 5514 && get16(udp + 6));
    uint8_t pseudo[12]; memcpy(pseudo, ip + 12, 8); pseudo[8] = 0; pseudo[9] = 17; pseudo[10] = (uint8_t)(length >> 8); pseudo[11] = (uint8_t)length;
    CHECK(folded(sum(udp, length, sum(pseudo, 12, 0))) == 0xffff);
    *payload = length - 8; return udp + 8;
}
static void frames(void)
{
    uint8_t f[1514]; size_t p;
    size_t n = netlog_build_frame(f, sizeof(f), &test_route, 7, "hi", 2);
    CHECK(n == 60);
    const uint8_t *body = check_frame(f, n, &p); CHECK(p == 2 && !memcmp(body, "hi", 2));
    char big[NETLOG_DATAGRAM_MAX]; memset(big, 'z', sizeof(big));
    n = netlog_build_frame(f, sizeof(f), &test_route, 8, big, sizeof(big));
    CHECK(n == 1514); body = check_frame(f, n, &p); CHECK(p == NETLOG_DATAGRAM_MAX);
    CHECK(!netlog_build_frame(f, sizeof(f), &test_route, 9, big, sizeof(big) + 1));
    puts("PASS Ethernet II/IPv4 (DF, header checksum)/UDP (pseudo-header checksum, RFC 5426 3.6) frames, 60..1514 octets");
}

static unsigned transmitted, refuse;
static char sent_text[200][NETLOG_DATAGRAM_MAX + 1];
/* fx-hangdiag2: a lockup report (NMI) or a panic arriving inside the other
 * polled sender, simulated from inside the transmit. */
static int reenter; static unsigned reentered_sent;
int netif_emergency_transmit(unsigned index, const void *frame, unsigned length)
{
    CHECK(index == 0);
    if (reenter == 1) { reenter = 0; reentered_sent = netlog_emergency_drain(NETLOG_EMERGENCY_RECORDS); }
    else if (reenter == 2) { reenter = 0; unsigned before = transmitted; netlog_panic_flush(); reentered_sent = transmitted - before; }
    if (refuse) { refuse--; return -16; }
    size_t p; const uint8_t *body = check_frame(frame, length, &p);
    CHECK(transmitted < 200);
    memcpy(sent_text[transmitted], body, p); sent_text[transmitted][p] = 0; transmitted++;
    return 0;
}
static void panic_path(void)
{
    netlog_reset();
    struct netlog_config c = { NETLOG_UNICAST, 5514, 0x0202000a, 0 };
    netlog_configure(&c, 0, 0);
    char text[64];
    for (unsigned i = 0; i < 100; i++) { snprintf(text, sizeof(text), "[t] record %u\n", i); netlog_capture(text, strlen(text), false, false); }
    netlog_panic_record("CIUKI_TEST v=1 run=00000000 seq=000001 probe=panic event=PANIC vector=none reason=test\n", 87);
    /* No route yet (network never came up): nothing is sent. */
    netlog_panic_flush(); CHECK(!transmitted);
    netlog_set_route(&test_route); netlog_set_boot_id("00112233aabbccdd");
    netlog_panic_flush();
    CHECK(transmitted == NETLOG_PANIC_BACKLOG + 1);
    CHECK(strstr(sent_text[0], "[t] record 36") && strstr(sent_text[NETLOG_PANIC_BACKLOG - 1], "[t] record 99"));
    CHECK(!strncmp(sent_text[NETLOG_PANIC_BACKLOG], "<0>1 - ciukios kernel 00112233aabbccdd panic", 44) &&
          strstr(sent_text[NETLOG_PANIC_BACKLOG], "event=PANIC vector=none reason=test"));
    struct netlog_stats s; netlog_snapshot(&s);
    CHECK(s.dropped == 36 && !s.queued && s.sent == NETLOG_PANIC_BACKLOG + 1);
    /* A busy device: the attempts stop after three consecutive failures. */
    transmitted = 0; refuse = 1000;
    for (unsigned i = 0; i < 10; i++) netlog_capture("[t] x\n", 6, false, false);
    netlog_panic_flush(); CHECK(!transmitted);
    refuse = 0;
    puts("PASS panic path: newest 64 records then the panic record by polled transmit, nothing without a route, bounded on a busy device");
}

/* fx-hangdiag: the lockup push sends the oldest records first, drops
 * nothing older, keeps a record the device refused, and stops at max. */
static void emergency_drain(void)
{
    netlog_reset(); transmitted = 0; refuse = 0;
    struct netlog_config c = { NETLOG_UNICAST, 5514, 0x0202000a, 0 };
    netlog_configure(&c, 0, 0);
    char text[64];
    for (unsigned i = 0; i < 100; i++) { snprintf(text, sizeof(text), "[t] stall %u\n", i); netlog_capture(text, strlen(text), false, false); }
    CHECK(netlog_emergency_drain(10) == 0 && !transmitted);   /* no route: nothing */
    netlog_set_route(&test_route); netlog_set_boot_id("00112233aabbccdd");
    CHECK(netlog_emergency_drain(10) == 10 && transmitted == 10);
    CHECK(strstr(sent_text[0], "[t] stall 0") && strstr(sent_text[9], "[t] stall 9"));
    struct netlog_stats st; netlog_snapshot(&st);
    CHECK(st.queued == 90 && !st.dropped);
    refuse = 1;
    CHECK(netlog_emergency_drain(10) == 0);                     /* refused: still queued */
    netlog_snapshot(&st); CHECK(st.queued == 90);
    CHECK(netlog_emergency_drain(NETLOG_EMERGENCY_RECORDS) == 90 && strstr(sent_text[10], "[t] stall 10") &&
          strstr(sent_text[99], "[t] stall 99"));
    netlog_snapshot(&st); CHECK(!st.queued && !st.dropped);
    /* fx-hangdiag2: neither polled sender re-enters the queue or the NIC
     * while the other runs; the outer one finishes in order. */
    transmitted = 0;
    for (unsigned i = 0; i < 20; i++) { snprintf(text, sizeof(text), "[t] again %u\n", i); netlog_capture(text, strlen(text), false, false); }
    reenter = 1; reentered_sent = 99;
    netlog_panic_flush();
    CHECK(!reentered_sent && transmitted == 20 && strstr(sent_text[0], "[t] again 0") && strstr(sent_text[19], "[t] again 19"));
    transmitted = 0;
    for (unsigned i = 0; i < 5; i++) { snprintf(text, sizeof(text), "[t] more %u\n", i); netlog_capture(text, strlen(text), false, false); }
    reenter = 2; reentered_sent = 99;
    CHECK(netlog_emergency_drain(NETLOG_EMERGENCY_RECORDS) == 5 && !reentered_sent && transmitted == 5 &&
          strstr(sent_text[4], "[t] more 4"));
    netlog_snapshot(&st); CHECK(!st.queued);
    transmitted = 0;
    puts("PASS emergency drain: oldest first, nothing dropped, a refused record stays queued, bounded per call; never re-entered by the panic flush or the reverse");
}

static void emit(void)
{
    netlog_reset();
    struct netlog_origin o = { "ciukios", "00112233aabbccdd", 1794182400000ll };
    struct netlog_record r = { .seq = 1, .uptime_ms = 10, .kind = NETLOG_HELLO };
    char out[NETLOG_DATAGRAM_MAX + 1];
    strcpy(r.app, "netlog");
    strcpy(r.text, "[netlog] hello boot_id=00112233aabbccdd build=deadbeef boots=417 identity=abc123 base="
           "8f2a6c1e00000000000000000000000000000000000000000000000000000000 collector=10.0.2.2 port=5514 queued=3 dropped=0 prevboot=0 replay=3");
    r.length = (uint16_t)strlen(r.text);
    netlog_format(out, sizeof(out), &o, &r); puts(out);
    const struct { uint8_t kind; const char *app, *text; } rows[] = {
        { NETLOG_PREVBOOT, "kernel", "CIUKI_TEST v=1 run=00000000 seq=000009 probe=panic event=PANIC vector=none reason=old" },
        { NETLOG_BOOT, "kernel", "[bootstat] bound adopt=0 previous_failed=0 failures=0 blamed=0x0 disabled=0x0 skipped=0x0 boot=417" },
        { NETLOG_RING, "kernel", "[net] stack ifaces=1 en0 link=up" },
        { NETLOG_SYSLOG, "SCANDISK", "C: no errors \"quoted\" ]" },
        { NETLOG_PANIC, "kernel", "CIUKI_TEST v=1 run=00000000 seq=000010 probe=panic event=PANIC vector=none reason=now" },
    };
    for (unsigned i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        r = (struct netlog_record){ .seq = i + (i >= 2 ? 3 : 2), .uptime_ms = 1000 * (i + 1), .kind = rows[i].kind };
        strcpy(r.app, rows[i].app); strcpy(r.text, rows[i].text); r.length = (uint16_t)strlen(r.text);
        netlog_format(out, sizeof(out), &o, &r); puts(out);
    }
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--emit")) { emit(); return 0; }
    netlog_host_now = 5;
    queue_model(); configure_moves(); lines_and_kinds(); settings(); exposure(); format(); frames(); panic_path(); emergency_drain();
    for (unsigned i = 0; i < MAXSEQ; i++) free(expected[i]);
    puts("PASS fx-ota netlog core host suite");
    return 0;
}
