/* SPDX-License-Identifier: MIT
 * fx-peerqual: the real netshare event loop (apps/netshare/daemon.c) on a
 * segment that loops broadcasts back to their sender, as Linux does and as
 * the isolated Samba peer run showed: the daemon's own AnnouncementRequest
 * came back, the daemon answered it at once with a HostAnnouncement plus a
 * new AnnouncementRequest, and the two frames stormed the segment (Samba's
 * nmbd then stopped answering WINS queries). MS-BRWS 2.2.2/3.3.6: only a new
 * local master browser sends an AnnouncementRequest; 3.2.5.1: a server
 * answers one after a random delay in [0, 30] s. Only the OS socket, clock
 * and configuration boundary is substituted. */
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

static uint64_t sim_ms, end_ms, injected_at;
static char cache_file[512];
static volatile sig_atomic_t running;   /* tentative: daemon.c defines it */
static int browse_fd = -1;
static struct ns_config fixture;
struct frame { uint32_t from; size_t size; uint8_t bytes[600]; };
static struct frame queue[64];
static unsigned head, tail, dropped, hosts, requests;
static uint64_t first_answer;

static int fixture_clock_gettime(clockid_t clock, struct timespec *t)
{ (void)clock; t->tv_sec = (time_t)(sim_ms / 1000); t->tv_nsec = (long)(sim_ms % 1000) * 1000000L; return 0; }
static int fixture_socket(int domain, int type, int protocol)
{ assert(domain == AF_INET && !protocol); (void)type; return open("/dev/null", O_RDONLY); }
static int fixture_bind(int fd, const struct sockaddr *a, socklen_t n)
{ assert(n == sizeof(struct sockaddr_in)); if (ntohs(((const struct sockaddr_in *)a)->sin_port) == 138) browse_fd = fd; return 0; }
static int fixture_listen(int fd, int n) { (void)fd; (void)n; return 0; }
static int fixture_setsockopt(int fd, int l, int o, const void *v, socklen_t n) { (void)fd; (void)l; (void)o; (void)v; (void)n; return 0; }
static void push(uint32_t from, const void *p, size_t n)
{
    if (tail - head == 64 || n > sizeof(queue[0].bytes)) { dropped++; return; }
    struct frame *f = &queue[tail++ % 64]; f->from = from; f->size = n; memcpy(f->bytes, p, n);
}
/* Every browse broadcast is counted and looped back to the sender. */
static ssize_t fixture_sendto(int fd, const void *p, size_t n, int f, const struct sockaddr *a, socklen_t l)
{
    (void)f; (void)l; const struct sockaddr_in *to = (const void *)a;
    if (fd == browse_fd && ntohs(to->sin_port) == 138) {
        const uint8_t *payload; size_t bytes; char source[17];
        uint32_t self = inet_addr("127.0.0.1");
        if (ns_browser_data(&fixture, p, n, self, &payload, &bytes, source) && bytes) {
            if (payload[0] == 2) requests++;
            if (payload[0] == 1) { hosts++; if (injected_at && sim_ms >= injected_at && !first_answer) first_answer = sim_ms; }
        }
        if (to->sin_addr.s_addr == inet_addr("127.255.255.255")) push(self, p, n);
    }
    return (ssize_t)n;
}
static int fixture_poll(struct pollfd *fds, nfds_t count, int timeout)
{
    (void)timeout; assert(count >= 2);
    for (nfds_t i = 0; i < count; i++) fds[i].revents = 0;
    /* A storm never lets simulated time advance: stop it and let main fail. */
    if (hosts + requests > 5000) { running = 0; return 0; }
    if (head != tail && fds[1].fd >= 0) { fds[1].revents = POLLIN; return 1; }
    sim_ms += 100;
    if (sim_ms >= end_ms) running = 0;
    /* At 300 s another server asks this one to announce itself. */
    if (!injected_at && sim_ms >= 300000) {
        uint8_t packet[600]; struct ns_config peer = fixture; strcpy(peer.computer, "PEER");
        uint32_t from = inet_addr("127.0.0.9");
        size_t n = ns_announce(&peer, from, 77, packet, sizeof(packet), 1); assert(n);
        push(from, packet, n); injected_at = sim_ms;
    }
    return 0;
}
static ssize_t fixture_recvfrom(int fd, void *out, size_t cap, int flags, struct sockaddr *address, socklen_t *size)
{
    (void)fd; (void)flags; assert(head != tail);
    struct frame *f = &queue[head++ % 64]; assert(cap >= f->size && *size == sizeof(struct sockaddr_in));
    memcpy(out, f->bytes, f->size);
    struct sockaddr_in from = { .sin_family = AF_INET, .sin_port = htons(138), .sin_addr = { .s_addr = f->from } };
    memcpy(address, &from, sizeof(from)); return (ssize_t)f->size;
}
static int fixture_load(const char *path, struct ns_config *c) { (void)path; *c = fixture; return 0; }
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

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    assert(argc == 2); snprintf(cache_file, sizeof(cache_file), "%s/browse.cache", argv[1]);
    ns_defaults(&fixture); fixture.files = 1; fixture.browse = 1;
    end_ms = 600000; running = 1;
    assert(!ns_daemon("unused"));
    printf("10 simulated minutes: %u HostAnnouncements, %u AnnouncementRequests, %u looped frames dropped; "
           "first answer %llu ms after the peer's request\n", hosts, requests, dropped,
           (unsigned long long)(first_answer ? first_answer - injected_at : 0));
    assert(!dropped && "the looped-back frames never outrun the segment");
    assert(requests == 1 && "one AnnouncementRequest, when this computer became local master browser");
    assert(hosts >= 10 && hosts <= 40 && "periodic announcements only, no storm");
    assert(first_answer && first_answer - injected_at <= 30000 + 100 && "a peer's request is answered within 30 s");
    puts("PASS netshare announcements: no storm from looped-back broadcasts, one AnnouncementRequest as new master, peer requests answered within 30 s");
    return 0;
}
