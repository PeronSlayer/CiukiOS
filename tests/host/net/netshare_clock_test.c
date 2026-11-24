/* SPDX-License-Identifier: MIT
 * fx-peerqual: the real netshare event loop (apps/netshare/daemon.c) keeps a
 * session whose activity stamp is later than the loop's own clock reading.
 *
 * receive() and transmit() stamp a client with a fresh now_ms(); the idle
 * check after them compared it with the pass's earlier `now` in unsigned
 * arithmetic, so whenever the clock ticked between the two readings the
 * difference wrapped and the live session was dropped. Against Samba's
 * smbclient this showed as random NT_STATUS_CONNECTION_RESET/DISCONNECTED in
 * the middle of a session (docs/validation/fx-peerqual.md). Here every clock
 * read advances one simulated millisecond, so the tick always happens: the
 * client must still receive its NEGOTIATE answer. Only the OS socket, clock
 * and configuration boundary is substituted; the client is a socketpair. */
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

static uint64_t sim_ms;
static int pair[2] = { -1, -1 }, listener = -1, accepted, answered, dropped;
static unsigned rounds;
static char cache_file[512];
static volatile sig_atomic_t running;   /* tentative: daemon.c defines it */

static int fixture_clock_gettime(clockid_t clock, struct timespec *t)
{ (void)clock; sim_ms++; t->tv_sec = (time_t)(sim_ms / 1000); t->tv_nsec = (long)(sim_ms % 1000) * 1000000L; return 0; }
static int fixture_socket(int domain, int type, int protocol)
{ assert(domain == AF_INET && !protocol); (void)type; return open("/dev/null", O_RDONLY); }
static int fixture_bind(int fd, const struct sockaddr *a, socklen_t n)
{ assert(n == sizeof(struct sockaddr_in)); if (ntohs(((const struct sockaddr_in *)a)->sin_port) == 445) listener = fd; return 0; }
static int fixture_listen(int fd, int n) { (void)fd; (void)n; return 0; }
static int fixture_setsockopt(int fd, int l, int o, const void *v, socklen_t n) { (void)fd; (void)l; (void)o; (void)v; (void)n; return 0; }
static ssize_t fixture_sendto(int fd, const void *p, size_t n, int f, const struct sockaddr *a, socklen_t l)
{ (void)fd; (void)p; (void)f; (void)a; (void)l; return (ssize_t)n; }
static ssize_t fixture_recvfrom(int fd, void *out, size_t cap, int flags, struct sockaddr *address, socklen_t *size)
{ (void)fd; (void)out; (void)cap; (void)flags; (void)address; (void)size; errno = EAGAIN; return -1; }
static int fixture_accept(int fd, struct sockaddr *a, socklen_t *n)
{ (void)a; (void)n; if (fd != listener || accepted) { errno = EAGAIN; return -1; } accepted = 1; return pair[0]; }
static int fixture_getsockname(int fd, struct sockaddr *a, socklen_t *n)
{
    (void)fd; struct sockaddr_in local = { .sin_family = AF_INET, .sin_port = htons(445), .sin_addr = { .s_addr = inet_addr("127.0.0.1") } };
    memcpy(a, &local, sizeof(local)); *n = sizeof(local); return 0;
}
/* The listening 445 socket is readable once; a client slot reports what the
 * socketpair really has. The test side watches its own end for the answer. */
static int fixture_poll(struct pollfd *fds, nfds_t count, int timeout)
{
    (void)timeout; sim_ms += 100; int ready = 0;
    for (nfds_t i = 0; i < count; i++) {
        fds[i].revents = 0;
        if (fds[i].fd < 0) continue;
        if (i < 4) { if (fds[i].fd == listener && !accepted) { fds[i].revents = POLLIN; ready++; } continue; }
        struct pollfd one = { fds[i].fd, fds[i].events, 0 };
        if (poll(&one, 1, 0) > 0) { fds[i].revents = one.revents; ready++; }
    }
    uint8_t reply[256]; ssize_t got = recv(pair[1], reply, sizeof(reply), MSG_DONTWAIT);
    if (got > 8 && reply[4] == 0xff && reply[8] == 0x72) answered = 1;
    if (got == 0) dropped = 1;
    if (answered || dropped || ++rounds > 600) running = 0;
    return ready;
}
static int fixture_load(const char *path, struct ns_config *c)
{
    (void)path; ns_defaults(c); c->files = 1;
    struct ns_share *s = &c->shares[0]; *s = (struct ns_share){ .present = 1, .type = NS_DISK, .access = NS_FULL };
    strcpy(s->name, "PUBLIC"); strcpy(s->path, "/"); return 0;
}
static const char *fixture_cache_path(void) { return cache_file; }

#define clock_gettime fixture_clock_gettime
#define socket fixture_socket
#define bind fixture_bind
#define listen fixture_listen
#define setsockopt fixture_setsockopt
#define sendto fixture_sendto
#define recvfrom fixture_recvfrom
#define accept fixture_accept
#define getsockname fixture_getsockname
#define poll fixture_poll
#define ns_load fixture_load
#define ns_cache_path fixture_cache_path
#include "../../../apps/netshare/daemon.c"
#undef clock_gettime
#undef socket
#undef bind
#undef listen
#undef setsockopt
#undef sendto
#undef recvfrom
#undef accept
#undef getsockname
#undef poll
#undef ns_load
#undef ns_cache_path

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    assert(argc == 2); snprintf(cache_file, sizeof(cache_file), "%s/browse.cache", argv[1]);
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    /* Direct-hosted NEGOTIATE (TCP 445 framing), NT LM 0.12 only. */
    uint8_t request[4 + 35 + 12] = { 0, 0, 0, 35 + 12, 0xff, 'S', 'M', 'B', 0x72 };
    request[4 + 9] = 0x18; request[4 + 10] = 0x01; request[4 + 11] = 0xc8;
    request[4 + 33] = 12; memcpy(request + 4 + 35, "\2NT LM 0.12", 12);
    assert(send(pair[1], request, sizeof(request), 0) == (ssize_t)sizeof(request));
    running = 1;
    assert(!ns_daemon("unused"));
    printf("accepted %d answered %d dropped %d after %u loop passes\n", accepted, answered, dropped, rounds);
    assert(accepted && "the 445 listener was opened and the client accepted");
    assert(answered && !dropped && "a session stamped after the pass's clock reading stays connected");
    puts("PASS netshare session clock: a client active after the loop's clock reading is answered, not dropped as idle");
    return 0;
}
