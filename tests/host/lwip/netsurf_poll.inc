/* fx-pollherd regression (B7 acceptance, 2026-11-28): NetSurf-shaped native
 * poll() over real lwIP TCP sockets, through the poll system call (pollfd
 * array copied in, pinned, copied out: syscalls.c poll_call/poll_captured),
 * as NetSurf's fetcher drives it (sdk/netsurf/port/fetch_ciuki.c event_wait,
 * net.c): several non-blocking connects polled for POLLOUT, TLS-style
 * partial reads (a 5-byte record header read in pieces, then the body in
 * small chunks), a peer that closes while the browser sleeps in poll, a
 * cancelled fetch whose descriptor is closed (and its number reused) while
 * the browser sleeps on it, and a second thread polling the same socket.
 * A server thread on the same stack answers with the adapter's own poll
 * (net_poll, owned capture) and sends each response in fragments.
 *
 * Checked after every call: canaries around the user pollfd array, fd and
 * events unchanged, revents within events|POLLERR|POLLHUP|POLLNVAL, the
 * return value equals the entries with revents, an fd -1 entry gets 0; every
 * received byte against the expected stream; a cancelled entry reports
 * POLLNVAL promptly. At each quiet point: no blocked poll is listed and no
 * poll entry is left on any socket head (cu_socket_poll_entries, a weak
 * host hook: absent on sources without per-socket heads). AddressSanitizer
 * with detect_stack_use_after_return (run.py) reports a wake that walks a
 * returned poll frame.
 * SPDX-License-Identifier: GPL-2.0-only */
unsigned cu_socket_poll_entries(void) __attribute__((weak));
#if __has_include(<ciuki/pollwait.h>)
#include <ciuki/pollwait.h>          /* net_poll_stats (absent before fx-pollherd) */
#define NSP_STATS 1
#endif
#define NSP_CONNS 4
#define NSP_ROUNDS 6 /* 8 PCBs a round; MEMP_NUM_TCP_PCB is 40 and closed ones linger */
#define NSP_STREAM_MAX 24576
#define NSP_POLL_AT 20000u
#define NSP_CANARY 32u
enum { NSP_FULL, NSP_TRUNCATED, NSP_STALL, NSP_PEER_CLOSE };
static pthread_mutex_t nsp_fd_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned char nsp_expected[NSP_CONNS][NSP_STREAM_MAX];
static unsigned nsp_length[NSP_CONNS];
static uint32_t nsp_lcg(uint32_t *s) { *s = *s * 1103515245u + 12345u; return *s >> 8; }
/* The stream of connection `id`: TLS-like records (5-byte header with the
 * body length, then the body), total length depending on `id`. */
static unsigned nsp_stream(unsigned id, unsigned char *out)
{
    uint32_t seed = 0x5eed0000u + id;
    unsigned total = 4000 + (id % 7) * 2900, at = 0;
    while (at + 5 < total) {
        unsigned body = 1 + nsp_lcg(&seed) % 3000;
        if (at + 5 + body > total) body = total - at - 5;
        out[at] = 0x17; out[at + 1] = 3; out[at + 2] = 3; out[at + 3] = (unsigned char)(body >> 8); out[at + 4] = (unsigned char)body;
        at += 5;
        for (unsigned k = 0; k < body; k++) out[at + k] = (unsigned char)(id * 131u + (at + k) * 7u + ((at + k) >> 8));
        at += body;
    }
    return at;
}
struct nsp_server {
    int listener;
    unsigned port, expected;            /* connections to accept this round */
    _Atomic bool done, failed;
};
static int nsp_locked_call(unsigned nr, unsigned b, unsigned c, unsigned d, unsigned s)
{
    pthread_mutex_lock(&nsp_fd_lock); int r = call(nr, b, c, d, s); pthread_mutex_unlock(&nsp_fd_lock); return r;
}
static void nsp_close(int fd)
{
    pthread_mutex_lock(&nsp_fd_lock); CHECK(!file_close(&client, fd)); pthread_mutex_unlock(&nsp_fd_lock);
}
/* The fixture server: accept, read the 8-byte request (connection id and
 * mode), answer in fragments with pauses, then close (or never answer). */
static void *nsp_server_main(void *arg)
{
    struct nsp_server *srv = arg;
    struct peer { int fd; unsigned id, mode, sent, got; unsigned char request[8]; bool answered, closed; } peers[NSP_CONNS];
    unsigned accepted = 0, finished = 0;
    static const unsigned pieces[] = { 5, 1, 7, 64, 300, 1460, 2048, 2, 3, 900 };
    unsigned piece = 0;
    uint64_t end = cu_now() + 20000;
    while (finished < srv->expected && cu_now() < end) {
        struct ciuki_pollfd q[NSP_CONNS + 1]; unsigned n = 0, map[NSP_CONNS + 1];
        if (accepted < srv->expected) { q[n] = (struct ciuki_pollfd){ srv->listener, POLLIN, 0 }; map[n++] = NSP_CONNS; }
        for (unsigned i = 0; i < accepted; i++) {
            struct peer *pe = &peers[i];
            if (pe->closed) continue;
            short events = pe->got < 8 ? POLLIN : (pe->mode == NSP_STALL ? POLLIN : POLLOUT);
            q[n] = (struct ciuki_pollfd){ pe->fd, events, 0 }; map[n++] = i;
        }
        int r = net_poll(&client, q, n, 2, NULL);
        if (r < 0) { atomic_store(&srv->failed, true); break; }
        for (unsigned j = 0; j < n; j++) {
            if (!q[j].revents) continue;
            if (map[j] == NSP_CONNS) {
                int fd = nsp_locked_call(CIUKI_SYS_ACCEPT, (unsigned)srv->listener, 0, 0, 0);
                if (fd >= 0) { peers[accepted] = (struct peer){ .fd = fd }; accepted++; }
                continue;
            }
            struct peer *pe = &peers[map[j]];
            if (pe->got < 8) {
                int got = net_socket_io(&client, pe->fd, pe->request + pe->got, 8 - pe->got, MSG_DONTWAIT, NULL, false, NULL);
                if (got > 0) pe->got += (unsigned)got;
                if (pe->got == 8) {
                    pe->id = pe->request[1]; pe->mode = pe->request[2];
                    if (pe->id >= NSP_CONNS) { atomic_store(&srv->failed, true); pe->id = 0; }
                    if (pe->mode == NSP_PEER_CLOSE) { cu_sleep(30); nsp_close(pe->fd); pe->closed = true; finished++; }
                }
                if (got == 0 && pe->got < 8) { nsp_close(pe->fd); pe->closed = true; finished++; }
                continue;
            }
            if (pe->mode == NSP_STALL) {
                /* The browser cancels: its close reaches us as end of file. */
                char byte; int got = net_socket_io(&client, pe->fd, &byte, 1, MSG_DONTWAIT, NULL, false, NULL);
                if (got == 0 || (got < 0 && got != -EAGAIN)) { nsp_close(pe->fd); pe->closed = true; finished++; }
                continue;
            }
            unsigned limit = pe->mode == NSP_TRUNCATED ? nsp_length[pe->id] / 2 : nsp_length[pe->id];
            unsigned size = pieces[piece++ % (sizeof(pieces) / sizeof(pieces[0]))];
            if (size > limit - pe->sent) size = limit - pe->sent;
            int sent = size ? net_socket_io(&client, pe->fd, nsp_expected[pe->id] + pe->sent, size, MSG_DONTWAIT, NULL, true, NULL) : 0;
            if (sent > 0) pe->sent += (unsigned)sent;
            else if (sent < 0 && sent != -EAGAIN) { atomic_store(&srv->failed, true); }
            if (piece % 3 == 0) cu_sleep(1);
            if (pe->sent == limit) { nsp_close(pe->fd); pe->closed = true; finished++; }
        }
    }
    if (finished < srv->expected) atomic_store(&srv->failed, true);
    for (unsigned i = 0; i < accepted; i++) if (!peers[i].closed) nsp_close(peers[i].fd);
    atomic_store(&srv->done, true);
    return NULL;
}
/* The browser's poll(): the user array with canaries, through the system
 * call. Returns the call's result; `fds` gets the copied-out array. */
static int nsp_poll(struct ciuki_pollfd *fds, unsigned n, int timeout)
{
    unsigned char *base = user + NSP_POLL_AT;
    memset(base - NSP_CANARY, 0xa5, NSP_CANARY);
    memcpy(base, fds, n * sizeof(*fds));
    memset(base + n * sizeof(*fds), 0x5a, NSP_CANARY);
    struct ciuki_pollfd before[NSP_CONNS + 4]; memcpy(before, fds, n * sizeof(*fds));
    int r = call(CIUKI_SYS_POLL, NSP_POLL_AT, n, (unsigned)timeout, 0);
    for (unsigned k = 0; k < NSP_CANARY; k++) CHECK(base[-1 - (int)k] == 0xa5 && base[n * sizeof(*fds) + k] == 0x5a);
    memcpy(fds, base, n * sizeof(*fds));
    if (r < 0) return r;
    int ready = 0;
    for (unsigned i = 0; i < n; i++) {
        CHECK(fds[i].fd == before[i].fd && fds[i].events == before[i].events);
        CHECK(!(fds[i].revents & ~(fds[i].events | POLLERR | POLLHUP | POLLNVAL)));
        if (fds[i].fd < 0) CHECK(!fds[i].revents);
        ready += fds[i].revents != 0;
    }
    CHECK(r == ready);
    return r;
}
struct nsp_conn { int fd; unsigned id, mode, got, record_left, header_got; unsigned char header[5]; bool connecting, sent, eof, cancelled; };
/* TLS-style reads: the 5-byte header in pieces, then the body in chunks. */
static void nsp_read(struct nsp_conn *c, uint32_t *seed)
{
    for (;;) {
        unsigned char chunk[512]; unsigned want;
        if (c->record_left) want = 1 + nsp_lcg(seed) % sizeof(chunk);
        else want = 1 + nsp_lcg(seed) % (5 - c->header_got);
        if (c->record_left && want > c->record_left) want = c->record_left;
        int got = net_socket_io(&client, c->fd, chunk, want, MSG_DONTWAIT, NULL, false, NULL);
        if (got == -EAGAIN) return;
        CHECK(got >= 0);
        if (!got) { c->eof = true; return; }
        CHECK(c->got + (unsigned)got <= nsp_length[c->id]);
        CHECK(!memcmp(chunk, nsp_expected[c->id] + c->got, (unsigned)got));
        c->got += (unsigned)got;
        if (c->record_left) c->record_left -= (unsigned)got;
        else {
            memcpy(c->header + c->header_got, chunk, (unsigned)got); c->header_got += (unsigned)got;
            if (c->header_got == 5) { CHECK(c->header[0] == 0x17); c->record_left = (unsigned)c->header[3] << 8 | c->header[4]; c->header_got = 0; }
        }
    }
}
struct nsp_second { int fd, result; short revents; _Atomic bool done; };
static void *nsp_second_poller(void *arg)
{
    struct nsp_second *s = arg;
    struct ciuki_pollfd q = { s->fd, POLLIN, 0 };
    s->result = net_poll(&client, &q, 1, 5000, NULL); s->revents = q.revents;
    atomic_store(&s->done, true);
    return NULL;
}
struct nsp_cancel { int fd, reused; bool reuse; _Atomic bool done; };
/* A second descriptor of the same socket (dup): closing the polled number
 * then leaves the socket open, so only the descriptor change can end the
 * poll (the socket's own head is not woken). */
static int nsp_dup(int fd)
{
    pthread_mutex_lock(&nsp_fd_lock);
    int copy = file_fd_reserve(&client); CHECK(copy >= 0);
    fds[fd].object->retain(fds[fd].object);
    CHECK(file_fd_publish(&client, copy, fds[fd].object, 0) == copy);
    pthread_mutex_unlock(&nsp_fd_lock);
    return copy;
}
static void *nsp_canceller(void *arg)
{
    struct nsp_cancel *c = arg;
    cu_sleep(30);
    /* Close and, when asked, take the same number again at once (lower
     * free numbers are taken by placeholders first, then released). */
    pthread_mutex_lock(&nsp_fd_lock);
    CHECK(!file_close(&client, c->fd));
    if (c->reuse) {
        int extra[CIUKI_OPEN_MAX]; unsigned extras = 0;
        for (;;) {
            int fd = call(CIUKI_SYS_SOCKET, AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0, 0); CHECK(fd >= 0);
            if (fd == c->fd) { c->reused = fd; break; }
            CHECK(extras < CIUKI_OPEN_MAX); extra[extras++] = fd;
        }
        while (extras) CHECK(!file_close(&client, extra[--extras]));
    }
    pthread_mutex_unlock(&nsp_fd_lock);
    atomic_store(&c->done, true);
    return NULL;
}
/* Closed sockets are reclaimed by the control worker: wait until only
 * `keep` remain (drain() waits for none). */
static void nsp_drain(unsigned keep)
{
    uint64_t end = cu_now() + 4000;
    while (net_socket_count() > keep) {
        if (cu_now() >= end) { extern void cu_socket_dump(void); cu_socket_dump(); CHECK(false); }
        cu_sleep(1);
    }
}
static void nsp_quiet(const char *where)
{
#ifdef NSP_STATS
    struct net_poll_stats s; net_poll_stats(&s);
    if (s.pollers) { fprintf(stderr, "%s: %u blocked polls listed\n", where, s.pollers); CHECK(false); }
#endif
    if (cu_socket_poll_entries && cu_socket_poll_entries()) {
        fprintf(stderr, "%s: %u poll entries left on socket heads\n", where, cu_socket_poll_entries()); CHECK(false);
    }
}
static void netsurf_poll_tests(void)
{
    for (unsigned id = 0; id < NSP_CONNS; id++) nsp_length[id] = nsp_stream(id, nsp_expected[id]);
    int idle = nsp_locked_call(CIUKI_SYS_SOCKET, AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0, 0); CHECK(idle >= 0);
    uint32_t seed = 1;
    unsigned polls = 0, cancels = 0, reuses = 0, dup_closes = 0, second_ok = 0, peer_closes = 0, truncated = 0, full = 0;
    uint64_t worst_cancel = 0;
    for (unsigned round = 0; round < NSP_ROUNDS; round++) {
        struct nsp_server srv = { .port = 30140 + round, .expected = NSP_CONNS };
        srv.listener = nsp_locked_call(CIUKI_SYS_SOCKET, AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0, 0); CHECK(srv.listener >= 0);
        struct ciuki_sockaddr_in a = address(srv.port);
        CHECK(!net_socket_bind(&client, srv.listener, &a, NULL) && !net_socket_listen(&client, srv.listener, 8, NULL));
        struct nsp_conn conns[NSP_CONNS];
        for (unsigned i = 0; i < NSP_CONNS; i++) {
            unsigned mode = (i + round) % 4;
            conns[i] = (struct nsp_conn){ .id = i, .mode = mode, .connecting = true };
            conns[i].fd = nsp_locked_call(CIUKI_SYS_SOCKET, AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0, 0); CHECK(conns[i].fd >= 0);
        }
        pthread_t server; CHECK(!pthread_create(&server, NULL, nsp_server_main, &srv));
        for (unsigned i = 0; i < NSP_CONNS; i++) CHECK(net_socket_connect(&client, conns[i].fd, &a, NULL) == -EINPROGRESS);
        struct nsp_second second = { .fd = -1 }; pthread_t second_thread; bool second_started = false;
        static const int timeouts[] = { 0, 3, 50, 1000 };
        uint64_t end = cu_now() + 15000;
        for (;;) {
            /* Fetches that finished, and the stalled one, leave the set; the
             * stalled one is cancelled below while the browser sleeps on it. */
            struct ciuki_pollfd fds[NSP_CONNS + 4]; unsigned n = 0, map[NSP_CONNS + 4];
            unsigned live = 0;
            for (unsigned i = 0; i < NSP_CONNS; i++) {
                struct nsp_conn *c = &conns[i];
                if (c->eof || c->cancelled || (c->mode == NSP_STALL && c->sent)) continue;
                live++;
                fds[n] = (struct ciuki_pollfd){ c->fd, c->connecting ? POLLOUT : POLLIN, 0 }; map[n++] = i;
            }
            if (!live) break;
            fds[n] = (struct ciuki_pollfd){ -1, POLLIN, 0 }; map[n++] = NSP_CONNS;
            fds[n] = (struct ciuki_pollfd){ idle, POLLIN, 0 }; map[n++] = NSP_CONNS;
            if (cu_now() >= end) {
                fprintf(stderr, "round %u stalled after %u polls; server done=%d failed=%d\n", round, polls,
                        atomic_load(&srv.done), atomic_load(&srv.failed));
                for (unsigned i = 0; i < NSP_CONNS; i++)
                    fprintf(stderr, "  conn %u fd=%d mode=%u connecting=%d sent=%d got=%u/%u eof=%d\n", i, conns[i].fd,
                            conns[i].mode, conns[i].connecting, conns[i].sent, conns[i].got, nsp_length[conns[i].id], conns[i].eof);
                extern void cu_socket_dump(void); cu_socket_dump();
                CHECK(false);
            }
            int r = nsp_poll(fds, n, timeouts[polls++ % 4]);
            CHECK(r >= 0);
            for (unsigned j = 0; j < n; j++) {
                if (map[j] == NSP_CONNS || !fds[j].revents) continue;
                struct nsp_conn *c = &conns[map[j]];
                CHECK(!(fds[j].revents & POLLNVAL));
                if (c->connecting) {
                    int error = -1; unsigned bytes = 4;
                    CHECK(!net_socket_option(&client, c->fd, 0, SOL_SOCKET, SO_ERROR, &error, &bytes, NULL) && !error);
                    c->connecting = false;
                    unsigned char request[8] = { 'N', (unsigned char)c->id, (unsigned char)c->mode, 0, 0, 0, 0, 0 };
                    CHECK(net_socket_io(&client, c->fd, request, 8, 0, NULL, true, NULL) == 8);
                    c->sent = true;
                    /* A second thread (a JS fetch or the download worker)
                     * polls the same socket; the browser leaves the data
                     * until it has seen it too. */
                    if (c->mode == NSP_FULL && !second_started) {
                        second.fd = c->fd; second_started = true;
                        CHECK(!pthread_create(&second_thread, NULL, nsp_second_poller, &second));
                    }
                    continue;
                }
                if (second_started && second.fd == c->fd && !atomic_load(&second.done)) {
                    uint64_t wait = cu_now() + 3000;
                    while (!atomic_load(&second.done)) { CHECK(cu_now() < wait); cu_sleep(1); }
                }
                nsp_read(c, &seed);
                if (c->eof) {
                    if (c->mode == NSP_FULL) { CHECK(c->got == nsp_length[c->id]); full++; }
                    if (c->mode == NSP_TRUNCATED) { CHECK(c->got == nsp_length[c->id] / 2); truncated++; }
                    if (c->mode == NSP_PEER_CLOSE) { CHECK(!c->got); peer_closes++; }
                    nsp_close(c->fd);
                }
            }
        }
        if (second_started) {
            CHECK(!pthread_join(second_thread, NULL) && second.result == 1 && (second.revents & POLLIN));
            second_ok++;
        }
        /* The stalled fetch is cancelled while the browser sleeps in poll on
         * it: its descriptor is closed by another thread and, every other
         * round, the number is reused at once by a new socket. */
        for (unsigned i = 0; i < NSP_CONNS; i++) {
            struct nsp_conn *c = &conns[i];
            if (c->mode != NSP_STALL || c->eof) continue;
            unsigned variant = round % 3;   /* 0 close, 1 close and reuse the number, 2 close one of two descriptors */
            int copy = variant == 2 ? nsp_dup(c->fd) : -1;
            struct nsp_cancel cancel = { .fd = c->fd, .reused = -1, .reuse = variant == 1 };
            pthread_t canceller; CHECK(!pthread_create(&canceller, NULL, nsp_canceller, &cancel));
            struct ciuki_pollfd q[3] = { { c->fd, POLLIN, 0 }, { -1, POLLIN, 0 }, { idle, POLLIN, 0 } };
            uint64_t start = cu_now();
            int r = nsp_poll(q, 3, 3000);
            uint64_t took = cu_now() - start;
            CHECK(!pthread_join(canceller, NULL));
            CHECK(r == 1 && q[0].revents == POLLNVAL && took < 1000);
            if (took > worst_cancel) worst_cancel = took;
            c->cancelled = true; cancels++;
            if (copy >= 0) { nsp_close(copy); dup_closes++; }
            if (cancel.reuse) {
                CHECK(cancel.reused >= 0);
                if (cancel.reused == c->fd) reuses++;
                nsp_close(cancel.reused);
            }
        }
        CHECK(!pthread_join(server, NULL) && !atomic_load(&srv.failed));
        nsp_close(srv.listener);
        nsp_quiet("after a round");
        nsp_drain(1);
    }
    nsp_close(idle); drain();
    nsp_quiet("at the end");
    CHECK(!live_pins);
    printf("PASS fx-pollherd NetSurf-shaped poll: %u rounds x %u TCP fetches through the poll system call (%u calls, canaries and "
           "copy-out intact), TLS-style partial reads verified (%u full, %u truncated, %u peer closes during poll), %u cancels "
           "during a blocked poll (POLLNVAL, worst %llu ms; %u with the number reused, %u closing one of two descriptors), "
           "%u second pollers on one socket; "
           "no blocked poll or socket-head entry left\n", NSP_ROUNDS, NSP_CONNS, polls, full, truncated, peer_closes, cancels,
           (unsigned long long)worst_cancel, reuses, dup_closes, second_ok);
}
