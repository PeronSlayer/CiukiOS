/* SPDX-License-Identifier: MIT
 * fx-netnbhd: peers announced on the LAN must appear in Files' Find Computer
 * (Network Neighborhood) and disappear when they leave, as in Windows 98.
 *
 * The real netshare event loop (apps/netshare/daemon.c) runs on a simulated
 * clock and writes its real published view; the real Files reader
 * (netshare_neighborhood_files.c, apps/files/network_objects.inc) reads it.
 * Both resolve the file with their production rule from USERPROFILE: the
 * build moves NS_PROFILES/NS_CACHE under the run directory (relative paths,
 * run with that directory as cwd). Only sockets, clock and sharing.cfg are
 * substituted.
 *
 * Phases (simulated seconds), session with a profile:
 *   10.0/10.5  ALPHA and BETA announce (MS-BRWS HostAnnouncement, 60 s period)
 *   15         Find Computer "*" lists ALPHA (with its address) and BETA
 *   20         BETA announces a server type of 0 (it stopped serving)
 *   25         BETA is gone, ALPHA is still listed
 *   200        ALPHA missed three periods: gone
 *   exit       the stopped service publishes an empty list: nothing listed
 * then a session without a profile (machine view): GAMMA announced, shown.
 * On the code before fx-netnbhd Files read /system/settings/browse.cache as
 * 64 x 80-byte records and never listed a peer. */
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
#include "../../../apps/netshare/browse_view.h"

const char *files_view_path(char out[NS_PATH]);
unsigned files_find(const char *query, char out[][48], unsigned cap);

static uint64_t sim_ms, end_ms;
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
{ (void)fd; (void)p; (void)f; (void)a; (void)l; return (ssize_t)n; }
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

#define clock_gettime fixture_clock_gettime
#define socket fixture_socket
#define bind fixture_bind
#define listen fixture_listen
#define setsockopt fixture_setsockopt
#define sendto fixture_sendto
#define poll fixture_poll
#define recvfrom fixture_recvfrom
#define ns_load fixture_load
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

/* A host announcement to WORKGROUP<1D>; types 0 announces that the server
 * stopped (MS-BRWS 3.2.5.2: the entry is removed from the list). */
static void announce(uint64_t at, const char *computer, const char *address, int stopping)
{
    struct ns_config peer; ns_defaults(&peer); strcpy(peer.computer, computer); strcpy(peer.comment, "LAN party peer");
    struct datagram *d = &queue[queued++]; d->at = at; d->from = inet_addr(address);
    d->size = ns_announce(&peer, d->from, (uint16_t)queued, d->bytes, sizeof(d->bytes), 0); assert(d->size);
    if (stopping) memset(d->bytes + 82 + 86 + 24, 0, 4);   /* HostAnnouncement ServerType */
}
static char found[64][48];
static unsigned count;
static int listed(const char *entry)
{ for (unsigned i = 0; i < count; i++) if (!strcmp(found[i], entry)) return 1; return 0; }
static int listed_name(const char *name)
{ size_t n = strlen(name); for (unsigned i = 0; i < count; i++) if (!strncmp(found[i], name, n) && found[i][n] == ' ') return 1; return 0; }
static void find(const char *label)
{
    count = files_find("*", found, 64);
    printf("t=%5.1f s %-28s Find Computer:", (double)sim_ms / 1000, label);
    for (unsigned i = 0; i < count; i++) printf(" [%s]", found[i]);
    printf("\n");
}
static const uint64_t checkpoint[] = { 15000, 25000, 200000 };
static unsigned next_checkpoint, phase;
static void observe(void)
{
    if (phase == 1 && next_checkpoint < 3 && sim_ms == checkpoint[next_checkpoint]) {
        if (next_checkpoint == 0) {
            find("ALPHA and BETA announced");
            assert(listed("ALPHA 127.0.0.31") && listed("BETA 127.0.0.32") && "announced peers are shown");
        } else if (next_checkpoint == 1) {
            find("BETA stopped serving");
            assert(listed("ALPHA 127.0.0.31") && !listed_name("BETA") && "a removed peer is gone");
        } else {
            find("ALPHA silent for 3 periods");
            assert(!listed_name("ALPHA") && !listed_name("BETA") && "an expired peer is gone");
        }
        next_checkpoint++;
    }
    if (phase == 2 && sim_ms == 15000) {
        find("GAMMA announced (no profile)");
        assert(listed("GAMMA 127.0.0.33"));
        next_checkpoint++;
    }
}
static void run(uint64_t until)
{ sim_ms = 0; end_ms = until; running = 1; assert(!ns_daemon("unused")); }

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    assert(argc == 2 && !chdir(argv[1]));
    assert(!mkdir("Windows", 0700) && !mkdir("Windows/Profiles", 0700) && !mkdir("Windows/Profiles/Alice", 0700) &&
           !mkdir("Windows/Profiles/Alice/Settings", 0700) && !mkdir("system", 0700) && !mkdir("system/settings", 0700));
    char files_path[NS_PATH];

    /* One location rule: the daemon's ns_cache_path() and Files resolve the
     * same file for a profile session, a profile-less one and a bad profile. */
    static const char *const profiles[] = { NS_PROFILES "Alice", NULL, NS_PROFILES "..", NS_PROFILES "Alice/x", "/elsewhere/Alice" };
    static const char *const expected[] = { NS_PROFILES "Alice/Settings/browse.cache", NS_CACHE, NS_CACHE, NS_CACHE, NS_CACHE };
    for (unsigned i = 0; i < 5; i++) {
        if (profiles[i]) assert(!setenv("USERPROFILE", profiles[i], 1)); else assert(!unsetenv("USERPROFILE"));
        const char *daemon = ns_cache_path(), *files = files_view_path(files_path);
        printf("USERPROFILE=%-24s daemon=%s files=%s\n", profiles[i] ? profiles[i] : "(unset)", daemon, files);
        assert(!strcmp(daemon, expected[i]) && !strcmp(files, expected[i]));
    }

    /* Session with a profile (the desktop's netshare --serve and Files). */
    assert(!setenv("USERPROFILE", NS_PROFILES "Alice", 1));
    announce(10000, "ALPHA", "127.0.0.31", 0);
    announce(10500, "BETA", "127.0.0.32", 0);
    announce(20000, "BETA", "127.0.0.32", 1);
    phase = 1; run(210000);
    assert(next_checkpoint == 3 && delivered == 3);
    find("service stopped");
    assert(!count && "the stopped service leaves no peer listed");
    struct stat st; assert(stat("system/settings/browse.cache", &st) && errno == ENOENT);

    /* Session without a profile: the machine view. */
    assert(!unsetenv("USERPROFILE"));
    announce(10000, "GAMMA", "127.0.0.33", 0);
    phase = 2; next_checkpoint = 0; run(20000);
    assert(next_checkpoint == 1 && delivered == 4);
    printf("PASS netshare neighborhood: Files lists announced peers from the daemon's view and drops removed and expired ones\n");
    return 0;
}
