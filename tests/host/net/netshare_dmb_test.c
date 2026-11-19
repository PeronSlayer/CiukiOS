/* SPDX-License-Identifier: MIT
 * fx-gap61 round 3 NW-6/NW-12: the real netshare event loop (apps/netshare/daemon.c) as a Windows 98 browser in
 * an NT domain spread over subnets (KB Q150800, MS-BRWS 3.1.6 and 3.3.6). Simulated clock and sockets; the
 * <name>[suffix] resolver is the daemon's own hook (on CiukiOS: ciuki_netbios_resolve, WINS, broadcast, LMHOSTS).
 *   phase 1  this computer wins the WORKGROUP election on its segment; it resolves WORKGROUP<1B> (the PDC),
 *            sends GetBackupListRequest, on the answer a MasterAnnouncement to PDC<00>, and pulls the
 *            domain-wide lists from the PDC (NetServerEnum2 sync started with PDC, group WORKGROUP).
 *   phase 2  Network Neighborhood selects FARDOM, which no local master announces: FARDOM<1B> answers with a
 *            backup list naming FARBDC only; FARBDC<20> is resolved and the sync goes there, group FARDOM. */
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../../../apps/netshare/browse_client.h"

static uint64_t sim_ms, end_ms;
static char cache_file[512];
struct datagram { uint64_t at; uint32_t from; uint8_t bytes[512]; size_t size; };
static struct datagram queue[8];
static unsigned queued, delivered;
static volatile sig_atomic_t running;
static void observe(void);
static void sent_datagram(const uint8_t *p, size_t n, uint32_t to, unsigned port);

static int fixture_clock_gettime(clockid_t clock, struct timespec *t)
{ (void)clock; t->tv_sec = (time_t)(sim_ms / 1000); t->tv_nsec = (long)(sim_ms % 1000) * 1000000L; return 0; }
static int fixture_socket(int domain, int type, int protocol) { assert(domain == AF_INET && !protocol); (void)type; return open("/dev/null", O_RDONLY); }
static int fixture_bind(int fd, const struct sockaddr *a, socklen_t n) { (void)fd; (void)a; (void)n; return 0; }
static int fixture_listen(int fd, int n) { (void)fd; (void)n; return 0; }
static int fixture_setsockopt(int fd, int l, int o, const void *v, socklen_t n) { (void)fd; (void)l; (void)o; (void)v; (void)n; return 0; }
static ssize_t fixture_sendto(int fd, const void *p, size_t n, int f, const struct sockaddr *a, socklen_t l)
{
    (void)fd; (void)f; assert(l == sizeof(struct sockaddr_in));
    const struct sockaddr_in *to = (const void *)a; sent_datagram(p, n, to->sin_addr.s_addr, ntohs(to->sin_port)); return (ssize_t)n;
}
static int fixture_poll(struct pollfd *fds, nfds_t count, int timeout)
{
    assert(timeout == 100 && count >= 2);
    for (nfds_t i = 0; i < count; i++) fds[i].revents = 0;
    sim_ms += 100; observe();
    if (sim_ms >= end_ms) running = 0;
    if (delivered < queued && sim_ms >= queue[delivered].at && fds[1].fd >= 0) { fds[1].revents = POLLIN; return 1; }
    return 0;
}
static ssize_t fixture_recvfrom(int fd, void *out, size_t cap, int flags, struct sockaddr *address, socklen_t *size)
{
    (void)fd; (void)flags; assert(delivered < queued);
    struct datagram *d = &queue[delivered++]; assert(cap >= d->size && *size == sizeof(struct sockaddr_in));
    memcpy(out, d->bytes, d->size);
    struct sockaddr_in from = { .sin_family = AF_INET, .sin_port = htons(138), .sin_addr = { .s_addr = d->from } };
    memcpy(address, &from, sizeof(from)); return (ssize_t)d->size;
}
static int fixture_load(const char *path, struct ns_config *c) { (void)path; ns_defaults(c); return 0; }
static const char *fixture_cache_path(void) { return cache_file; }

#define clock_gettime fixture_clock_gettime
#define socket fixture_socket
#define bind fixture_bind
#define listen fixture_listen
#define setsockopt fixture_setsockopt
#define sendto fixture_sendto
#define poll fixture_poll
#define recvfrom fixture_recvfrom
#define ns_load fixture_load
#define ns_cache_path fixture_cache_path
#include "../../../apps/netshare/daemon.c"
#undef clock_gettime
#undef socket
#undef bind
#undef listen
#undef setsockopt
#undef sendto
#undef poll
#undef recvfrom
#undef ns_load
#undef ns_cache_path

/* The NetServerEnum2 replication client (browse_client.c, tested by netshare_browse_test) is replaced by a
 * recorder: this test checks which browser the daemon asks, for which group. */
static unsigned syncs_started; static uint32_t sync_address; static char sync_name[16], sync_group[16];
void ns_sync_init(struct ns_sync *s) { memset(s, 0, sizeof(*s)); s->fd = -1; }
void ns_sync_close(struct ns_sync *s) { s->fd = -1; }
int ns_sync_start(struct ns_sync *s, uint32_t address, const char *name, const struct ns_config *c, uint64_t now)
{ (void)s; (void)now; syncs_started++; sync_address = address; snprintf(sync_name, 16, "%s", name); snprintf(sync_group, 16, "%s", c->workgroup); return 1; }
int ns_sync_step(struct ns_sync *s, struct ns_browser *b, uint64_t now) { (void)s; (void)b; (void)now; return 0; }

static const uint32_t PDC = 0x0500000a, FARPDC = 0x0900000a, FARBDC = 0x0a00000a;   /* 10.0.0.5, .9, .10 */
static unsigned lookups_1b; static char last_lookup[20];
static int resolver(const char *name, unsigned suffix, uint32_t *address)
{
    snprintf(last_lookup, sizeof(last_lookup), "%s<%02X>", name, suffix);
    if (suffix == 0x1b) lookups_1b++;
    if (suffix == 0x1b && ns_equal(name, "WORKGROUP")) { *address = PDC; return 0; }
    if (suffix == 0x1b && ns_equal(name, "FARDOM")) { *address = FARPDC; return 0; }
    if (suffix == 0x20 && ns_equal(name, "FARBDC")) { *address = FARBDC; return 0; }
    errno = EHOSTUNREACH; return -1;
}
static void decode(const uint8_t *p, char out[17]) { for (unsigned i = 0; i < 16; i++) out[i] = (char)(((p[1 + 2 * i] - 'A') << 4) | (p[2 + 2 * i] - 'A')); out[16] = 0; }
static unsigned requests, announcements; static uint32_t announced_to; static char request_to[17], announce_to[17], announced_name[17];
/* Answer a GetBackupListRequest the way an NT PDC does: GetBackupListResponse to <requester>[0x00]. */
static void sent_datagram(const uint8_t *p, size_t n, uint32_t to, unsigned port)
{
    if (port != 138 || n < 82 + 86 + 2 || to == htonl(0x7fffffffu)) return;
    const uint8_t *frame = p + 82 + 86; char destination[17], source[17]; decode(p + 48, destination); decode(p + 14, source);
    if (frame[0] == 9 && (to == PDC || to == FARPDC)) {
        assert(p[0] == 0x10 && destination[15] == 0x1b); requests++; memcpy(request_to, destination, 17);
        struct ns_config peer; ns_defaults(&peer); strcpy(peer.computer, to == PDC ? "PDC" : "FARPDC");
        uint8_t answer[64] = { 0x0a, 0, frame[2], frame[3], frame[4], frame[5] }; size_t bytes = 6;
        const char *list = to == PDC ? "PDC\0BDC\0" : "FARBDC\0"; size_t list_bytes = to == PDC ? 8 : 7;
        answer[1] = to == PDC ? 2 : 1; memcpy(answer + 6, list, list_bytes); bytes += list_bytes;
        char requester[16]; memcpy(requester, source, 15); requester[15] = 0; for (int i = 14; i >= 0 && requester[i] == ' '; i--) requester[i] = 0;
        struct datagram *d = &queue[queued++]; assert(queued <= 8); d->at = sim_ms + 200; d->from = to;
        d->size = ns_browser_emit(&peer, to, 900 + (uint16_t)queued, requester, 0, answer, bytes, d->bytes, sizeof(d->bytes), 1); assert(d->size);
    } else if (frame[0] == 0x0d) {
        assert(p[0] == 0x10); announcements++; announced_to = to; memcpy(announce_to, destination, 17); snprintf(announced_name, 17, "%s", (const char *)frame + 1);
    }
}
static void select_group(const char *group)
{
    char path[600]; snprintf(path, sizeof(path), "%s.request", cache_file);
    char name[16] = { 0 }; snprintf(name, sizeof(name), "%s", group);
    FILE *f = fopen(path, "wb"); assert(f && fwrite(name, 1, 16, f) == 16); fclose(f);
}
static unsigned phase1_syncs, phase1_announcements;
static void observe(void)
{
    if (sim_ms == 100000) {
        phase1_syncs = syncs_started; phase1_announcements = announcements;
        printf("t=100 s: 1B lookups=%u requests=%u announcements=%u syncs=%u (%s, group %s)\n", lookups_1b, requests, announcements, syncs_started, sync_name, sync_group);
        assert(requests == 1 && !strcmp(request_to, "WORKGROUP      \x1b"));
        assert(announcements == 1 && announced_to == PDC && !memcmp(announce_to, "PDC            \0", 16) && strlen(announced_name));
        assert(syncs_started == 1 && sync_address == PDC && !strcmp(sync_name, "PDC") && !strcmp(sync_group, "WORKGROUP"));
        select_group("FARDOM");
    }
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    assert(argc == 2); snprintf(cache_file, sizeof(cache_file), "%s/browse.cache", argv[1]);
    ns_dmb_resolver = resolver;
    end_ms = 140000; running = 1;
    assert(!ns_daemon("unused"));
    printf("t=140 s: requests=%u announcements=%u syncs=%u (%s at %08x, group %s), last lookup %s\n", requests, announcements, syncs_started, sync_name, sync_address, sync_group, last_lookup);
    /* Remote domain: the request went to FARDOM<1B>; the PDC listed only FARBDC, resolved as FARBDC<20>. */
    assert(requests == 2 && !strcmp(request_to, "FARDOM         \x1b"));
    assert(announcements == phase1_announcements && "a remote domain gets no MasterAnnouncement");
    assert(syncs_started == phase1_syncs + 1 && sync_address == FARBDC && !strcmp(sync_name, "FARBDC") && !strcmp(sync_group, "FARDOM"));
    assert(!strcmp(last_lookup, "FARBDC<20>"));
    puts("PASS netshare domain master browser: segment master announces to WORKGROUP<1B> (PDC) and merges its lists; remote FARDOM browsed through FARDOM<1B> and the backup browser it names");
    return 0;
}
