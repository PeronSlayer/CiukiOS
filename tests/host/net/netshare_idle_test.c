/* SPDX-License-Identifier: MIT
 * fx-netshare-io: the real netshare event loop (apps/netshare/daemon.c) on a
 * simulated clock. Evidence (fxota-e2e serial, 15 min of an idle desktop):
 * 3317 "[storage] barrier task=netshare" records, one fsynced rewrite of the
 * browse cache at every 2 s refresh. Windows 98 keeps the browse list in
 * memory (MS-BRWS); only a changed list may reach the disk, coalesced.
 *
 * Phases (simulated seconds):
 *   0-60      start, name registration, election, own announcements
 *   60-960    idle: zero writes, zero fsyncs, zero renames of the cache
 *   960       three hosts announce within 0.6 s: exactly one write
 *   960-1140  idle again (own re-announcements every 60 s): zero writes
 *   1140-1142 the three hosts expire over two refreshes: one coalesced write
 *   exit      the stopped service publishes an empty list: one write
 * Only the OS socket/clock/config boundary is substituted. On the code
 * before fx-netshare-io the idle phase counts 465 fsynced rewrites. */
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
#include "../../../apps/netshare/share.h"

static uint64_t sim_ms, end_ms;
static char cache_file[512];
static unsigned cache_opens, cache_renames, fsyncs, sent;
struct datagram { uint64_t at; uint32_t from; uint8_t bytes[512]; size_t size; };
static struct datagram queue[8];
static unsigned queued, delivered;
static void observe(void);
static volatile sig_atomic_t running;   /* tentative: daemon.c defines it */

static int fixture_clock_gettime(clockid_t clock, struct timespec *t)
{ (void)clock; t->tv_sec = (time_t)(sim_ms / 1000); t->tv_nsec = (long)(sim_ms % 1000) * 1000000L; return 0; }
static int fixture_socket(int domain, int type, int protocol)
{ assert(domain == AF_INET && !protocol); (void)type; return open("/dev/null", O_RDONLY); }
static int fixture_bind(int fd, const struct sockaddr *a, socklen_t n) { (void)fd; (void)a; (void)n; return 0; }
static int fixture_listen(int fd, int n) { (void)fd; (void)n; return 0; }
static int fixture_setsockopt(int fd, int l, int o, const void *v, socklen_t n) { (void)fd; (void)l; (void)o; (void)v; (void)n; return 0; }
static ssize_t fixture_sendto(int fd, const void *p, size_t n, int f, const struct sockaddr *a, socklen_t l)
{ (void)fd; (void)p; (void)f; (void)a; (void)l; sent++; return (ssize_t)n; }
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
static FILE *fixture_fopen(const char *path, const char *mode)
{
    if (strchr(mode, 'w') && !strncmp(path, cache_file, strlen(cache_file))) cache_opens++;
    return fopen(path, mode);
}
static int fixture_rename(const char *from, const char *to)
{ if (!strcmp(to, cache_file)) { cache_renames++; if (getenv("NS_TRACE")) printf("write at %llu ms\n", (unsigned long long)sim_ms); } return rename(from, to); }
static __attribute__((unused)) int fixture_fsync(int fd) { fsyncs++; return fsync(fd); }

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
#define fopen fixture_fopen
#define rename fixture_rename
#define fsync fixture_fsync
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
#undef fopen
#undef rename
#undef fsync

static void announce(uint64_t at, const char *computer, const char *address)
{
    struct ns_config peer; ns_defaults(&peer); strcpy(peer.computer, computer); strcpy(peer.comment, "peer");
    struct datagram *d = &queue[queued++]; d->at = at; d->from = inet_addr(address);
    d->size = ns_announce(&peer, d->from, (uint16_t)queued, d->bytes, sizeof(d->bytes), 0); assert(d->size);
}
static unsigned writes(void) { return cache_opens + cache_renames + fsyncs; }
static unsigned unheld;                 /* published entries with a timed expiry */
static unsigned published(struct ns_browser *b, unsigned *groups)
{
    FILE *f = fopen(cache_file, "rb"); assert(f);
    assert(fread(b, 1, sizeof(*b), f) == sizeof(*b) && fgetc(f) == EOF); fclose(f);
    unsigned peers = 0; *groups = 0;
    for (unsigned i = 0; i < NS_PEERS; i++) {
        if (b->peers[i].name[0]) { peers++; unheld += b->peers[i].expires != NS_HELD; }
        if (b->groups[i].name[0]) { (*groups)++; unheld += b->groups[i].expires != NS_HELD; }
    }
    /* The Sharing window's reader (ui.c) keeps every held entry. */
    struct ns_browser copy = *b; unheld += (unsigned)ns_browser_expire(&copy, sim_ms);
    return peers;
}
/* Checkpoints sampled inside the single daemon run (its list is in memory). */
static const uint64_t checkpoint[] = { 60000, 960000, 970000, 1140000, 1150000 };
static unsigned count_at[5], peers_at[5], groups_at[5], next_checkpoint;
static struct ns_browser view;
static void observe(void)
{
    if (next_checkpoint < 5 && sim_ms == checkpoint[next_checkpoint]) {
        count_at[next_checkpoint] = writes();
        peers_at[next_checkpoint] = published(&view, &groups_at[next_checkpoint]);
        printf("t=%4llu s: cache opens=%u renames=%u fsyncs=%u, published peers=%u groups=%u\n",
               (unsigned long long)(sim_ms / 1000), cache_opens, cache_renames, fsyncs,
               peers_at[next_checkpoint], groups_at[next_checkpoint]);
        next_checkpoint++;
    }
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    assert(argc == 2); snprintf(cache_file, sizeof(cache_file), "%s/browse.cache", argv[1]);
    announce(960100, "PEER1", "127.0.0.21");
    announce(960400, "PEER2", "127.0.0.22");
    announce(960700, "PEER3", "127.0.0.23");
    end_ms = 1150000; running = 1;
    assert(!ns_daemon("unused"));
    assert(next_checkpoint == 5 && delivered == 3 && sent);
    unsigned idle = count_at[1] - count_at[0];
    printf("idle 60-960 s: %u cache opens+renames+fsyncs (each refresh rewrote and fsynced it before fx-netshare-io)\n", idle);
    assert(idle == 0 && "an idle browser writes nothing");
    /* Start: the service registered, won the election and published itself. */
    assert(peers_at[0] == 1 && groups_at[0] == 1 && !strcmp(view.selected, "WORKGROUP") && !unheld);
    /* Three announcements within 0.6 s: one coalesced, unsynced write. */
    assert(peers_at[2] == 4 && count_at[2] - count_at[1] == 2 && cache_opens && !fsyncs);
    printf("change at 960 s: one coalesced write (open+rename, no fsync)\n");
    /* Own re-announcements refresh expiry only: nothing reaches the disk. */
    assert(count_at[3] == count_at[2] && peers_at[3] == 4);
    /* The three silent hosts expire in one refresh: one write removes them. */
    assert(peers_at[4] == 1 && count_at[4] - count_at[3] == 2);
    printf("expiry at ~1142 s: one write\n");
    /* Stopped service: the view is published empty, once. */
    unsigned groups = 0; assert(published(&view, &groups) == 0 && !groups && writes() - count_at[4] == 2 && !fsyncs && !unheld);
    printf("PASS netshare idle: zero writes while idle, one coalesced write per change\n");
    return 0;
}
