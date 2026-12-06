/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2: the console bridge service (console_bridge.h). The
 * worker thread accepts call-101 service 7 connections and moves validated
 * requests to the frame thread, which applies them with the desktop's own
 * code; nothing here changes desktop state. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "console_bridge.h"
#include "../logon/logon_proto.h"
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

const char *desk_bridge_op_name(uint32_t op)
{
    static const char *const names[] = {"?", "launch", "reload", "sound-reload", "display", "volume", "power", "query", "fonts", "joystick", "animation-trace"};
    return op < sizeof(names) / sizeof(*names) ? names[op] : "?";
}
static int terminated(const char *s, size_t cap) { return memchr(s, 0, cap) != NULL; }
int desk_bridge_unpack_args(const struct desk_bridge_request *q, const char **args, unsigned cap)
{
    if (!q || q->values[0] != DESK_BRIDGE_LAUNCH_ARGV || q->values[1] > DESK_BRIDGE_ARGC_MAX ||
        q->values[1] > cap || q->values[2] > sizeof(q->argument) || q->values[3]) return -EINVAL;
    unsigned at = 0;
    for (unsigned i = 0; i < q->values[1]; i++) {
        if (at >= q->values[2]) return -EINVAL;
        if (args) args[i] = q->argument + at;
        for (;;) {
            if (at >= q->values[2]) return -EINVAL;
            unsigned char c = (unsigned char)q->argument[at++];
            if (!c) break;
            if (c < 32 || c == 127) return -EINVAL;
        }
    }
    return at == q->values[2] ? (int)q->values[1] : -EINVAL;
}
int desk_bridge_pack_args(struct desk_bridge_request *q, const char *const *args, unsigned count)
{
    if (!q || count > DESK_BRIDGE_ARGC_MAX || (count && !args)) return -E2BIG;
    memset(q->argument, 0, sizeof(q->argument));
    q->values[0] = DESK_BRIDGE_LAUNCH_ARGV;
    q->values[1] = count; q->values[2] = 0; q->values[3] = 0;
    for (unsigned i = 0; i < count; i++) {
        if (!args[i]) return -EINVAL;
        size_t n = strlen(args[i]) + 1;
        if (n > sizeof(q->argument) - q->values[2]) return -E2BIG;
        memcpy(q->argument + q->values[2], args[i], n);
        q->values[2] += (uint32_t)n;
    }
    int n = desk_bridge_unpack_args(q, NULL, DESK_BRIDGE_ARGC_MAX);
    return n < 0 ? n : 0;
}
int desk_bridge_validate(const struct desk_bridge_request *q)
{
    if (!q || q->magic != DESK_BRIDGE_MAGIC || q->version != DESK_BRIDGE_VERSION || !q->op || q->op >= DESK_BRIDGE_OPS) return -EINVAL;
    if (!terminated(q->program, sizeof(q->program)) || (q->op != DESK_BRIDGE_JOYSTICK && !terminated(q->argument, sizeof(q->argument)))) return -EINVAL;
    switch (q->op) {
    case DESK_BRIDGE_LAUNCH: {
        const char *name = q->program;
        if (q->values[0]) {
            if (!strcmp(name, DESK_BRIDGE_SHELL_OPEN) || desk_bridge_unpack_args(q, NULL, DESK_BRIDGE_ARGC_MAX) < 0) return -EINVAL;
        } else {
            if (q->values[1] || q->values[2] || q->values[3]) return -EINVAL;
            for (const unsigned char *p = (const unsigned char *)q->argument; *p; p++) if (*p < 32 || *p == 127) return -EINVAL;
        }
        /* fx-sshfix L6: the shell's open of one absolute path or URL (the
         * desktop's shell_open_path rules: '/', a drive letter, http(s)). */
        if (!strcmp(name, DESK_BRIDGE_SHELL_OPEN)) {
            const char *a = q->argument;
            int drive = ((a[0] >= 'A' && a[0] <= 'Z') || (a[0] >= 'a' && a[0] <= 'z')) && a[1] == ':' && (a[2] == '\\' || a[2] == '/');
            return a[0] == '/' || drive || !strncmp(a, "http://", 7) || !strncmp(a, "https://", 8) ? 0 : -EINVAL;
        }
        if (!strncmp(name, "/Programs/", 10)) name += 10;
        if (!*name || strpbrk(name, "/\\ \t")) return -EINVAL;
        for (const unsigned char *p = (const unsigned char *)name; *p; p++)
            if (*p < 32 || *p == 127) return -EINVAL;
        return 0;
    }
    case DESK_BRIDGE_DISPLAY: return q->values[0] && q->values[0] <= 0xffffu ? 0 : -EINVAL;
    case DESK_BRIDGE_VOLUME: return q->values[0] <= 100 && q->values[1] <= 100 && q->values[2] <= 1 ? 0 : -EINVAL;
    case DESK_BRIDGE_POWER:   /* fx-sshfix round 3: FORCE only with Stand by or Hibernate */
        return q->values[0] >= DESK_BRIDGE_POWER_STANDBY && q->values[0] <= DESK_BRIDGE_POWER_LOGOFF &&
               !(q->values[1] & ~DESK_BRIDGE_POWER_FORCE) && !(q->values[0] == DESK_BRIDGE_POWER_LOGOFF && q->values[1]) ? 0 : -EINVAL;
    case DESK_BRIDGE_FONTS: return q->values[0] <= DESK_BRIDGE_FONTS_REMOVE && (q->values[0] == DESK_BRIDGE_FONTS_LIST || q->argument[0]) ? 0 : -EINVAL;
    case DESK_BRIDGE_ANIMATION_TRACE:
        return q->values[0] <= 256u && !q->values[1] && !q->values[2] && !q->values[3] &&
            !q->program[0] && !q->argument[0] ? 0 : -EINVAL;
    default: return 0;
    }
}

/* A connection and its CSC1 request frame being reassembled (the kernel
 * delivers a service body in fragments of CIUKI_SECURITY_SERVICE_FRAGMENT_MAX). */
struct bridge_client { int fd; uint32_t pid, uid, generation; int busy; uint8_t header[64]; uint8_t body[sizeof(struct desk_bridge_request)]; uint32_t got; };
struct bridge_item {
    int state; unsigned client; int fd; uint32_t pid, uid; uint8_t header[64];
    struct desk_bridge_request q; struct desk_bridge_reply r;
    uint32_t token;                        /* fx-sshfix L6: deferred LAUNCH */
    int deferred, early; int32_t early_result;
    uint64_t waiting_since;
};
#define CSC1 0x31435343u   /* the call-101 service frame (apps/logon/logon_proto.c) */
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
enum { ITEM_FREE, ITEM_QUEUED, ITEM_APPLYING, ITEM_DONE, ITEM_WAITING };
static uint64_t now_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
struct desk_bridge {
    struct desk_bridge_io io;
    pthread_mutex_t lock;
    int listener, thread_started, stopping;
    pthread_t thread;
    uint32_t uid;
    struct bridge_client clients[DESK_BRIDGE_CLIENTS];
    struct bridge_item items[DESK_BRIDGE_QUEUE];
    int applying;          /* fx-sshfix L6: the item apply() is running for, -1 */
    uint32_t tokens;
};

static void note(struct desk_bridge *b, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void note(struct desk_bridge *b, const char *format, ...)
{
    char line[200]; va_list ap; va_start(ap, format); vsnprintf(line, sizeof(line), format, ap); va_end(ap);
    if (b->io.log) b->io.log(b->io.ctx, line);
    else fprintf(stderr, "%s\n", line);
}
static int security(struct desk_bridge *b, struct ciuki_security_args *a, uint32_t op, const void *in, void *out)
{
    a->version = 1; a->size = 64; a->operation = op;
    return b->io.sys->security(b->io.sys->ctx, a, in, in ? 64 : 0, out, out ? 64 : 0);
}

struct desk_bridge *desk_bridge_create(const struct desk_bridge_io *io)
{
    if (!io || !io->sys || !io->apply) return NULL;
    struct desk_bridge *b = calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->io = *io; b->listener = -1; b->uid = CIUKI_UID_INVALID; b->applying = -1;
    pthread_mutex_init(&b->lock, NULL);
    for (unsigned i = 0; i < DESK_BRIDGE_CLIENTS; i++) b->clients[i].fd = -1;
    return b;
}
uint32_t desk_bridge_uid(const struct desk_bridge *b) { return b ? b->uid : CIUKI_UID_INVALID; }
int desk_bridge_listen(struct desk_bridge *b)
{
    if (!b) return -EINVAL;
    struct ciuki_security_args a; struct ciuki_credential self;
    memset(&a, 0, sizeof(a)); memset(&self, 0, sizeof(self));
    int e = security(b, &a, CIUKI_SECURITY_QUERY_SELF, NULL, &self);
    if (e) return e;
    if (!self.session_id || self.uid == CIUKI_UID_SYSTEM || self.uid == CIUKI_UID_INVALID) return -EPERM;   /* a console session's user only */
    b->uid = self.uid;
    struct ciuki_security_link in = {.version = 1, .size = 64, .service = CIUKI_SECURITY_SERVICE_DESKTOP}, out;
    memset(&out, 0, sizeof(out)); memset(&a, 0, sizeof(a));
    e = security(b, &a, CIUKI_SECURITY_SERVICE_LISTEN, &in, &out);
    if (e) return e;
    if (out.endpoint_fd < 0 || out.service != CIUKI_SECURITY_SERVICE_DESKTOP) {
        if (out.endpoint_fd >= 0) b->io.sys->close(b->io.sys->ctx, out.endpoint_fd);
        return -EIO;
    }
    b->listener = out.endpoint_fd;
    note(b, "[desktop] console bridge listening uid=%u", (unsigned)b->uid);
    return 0;
}
unsigned desk_bridge_fds(struct desk_bridge *b, int *fds, unsigned cap)
{
    unsigned n = 0;
    if (b->listener >= 0 && n < cap) fds[n++] = b->listener;
    for (unsigned i = 0; i < DESK_BRIDGE_CLIENTS && n < cap; i++) if (b->clients[i].fd >= 0 && !b->clients[i].busy) fds[n++] = b->clients[i].fd;
    return n;
}
static void client_close(struct desk_bridge *b, struct bridge_client *c)
{
    if (c->fd >= 0) b->io.sys->close(b->io.sys->ctx, c->fd);
    *c = (struct bridge_client){.fd = -1};
}
/* The reply frames: the request's header (service, op, id, endpoint
 * generation) with kind 2, status 0 and the reply body in fragments. */
static void send_reply(struct desk_bridge *b, int fd, const uint8_t header[64], const struct desk_bridge_reply *r)
{
    const uint8_t *body = (const uint8_t *)r;
    for (uint32_t at = 0; at < sizeof(*r);) {
        uint32_t take = sizeof(*r) - at;
        if (take > CIUKI_SECURITY_SERVICE_FRAGMENT_MAX) take = CIUKI_SECURITY_SERVICE_FRAGMENT_MAX;
        struct ciuki_message m; memset(&m, 0, sizeof(m));
        memcpy(m.data, header, 64);
        wr32(m.data + 20, 2); wr32(m.data + 36, take); wr32(m.data + 48, 0); wr32(m.data + 52, sizeof(*r)); wr32(m.data + 56, at); wr32(m.data + 60, 0);
        memcpy(m.data + 64, body + at, take); m.length = 64 + take;
        if (b->io.sys->send(b->io.sys->ctx, fd, &m)) return;
        at += take;
    }
}
static void refuse(struct desk_bridge *b, struct bridge_client *c, const struct desk_bridge_request *q, int error)
{
    struct desk_bridge_reply r; memset(&r, 0, sizeof(r));
    r.magic = DESK_BRIDGE_MAGIC; r.version = DESK_BRIDGE_VERSION; r.op = q->op; r.serial = q->serial; r.result = error;
    send_reply(b, c->fd, c->header, &r);
    note(b, "[desktop] console bridge %s uid=%u pid=%u result=%d", desk_bridge_op_name(q->op), (unsigned)c->uid, (unsigned)c->pid, error);
}
static int accept_one(struct desk_bridge *b)
{
    struct ciuki_security_link in = {.version = 1, .size = 64, .service = CIUKI_SECURITY_SERVICE_DESKTOP}, out;
    struct ciuki_security_args a; memset(&a, 0, sizeof(a)); memset(&out, 0, sizeof(out));
    if (security(b, &a, CIUKI_SECURITY_SERVICE_ACCEPT, &in, &out) || out.endpoint_fd < 0) return 0;
    struct ciuki_credential peer; memset(&peer, 0, sizeof(peer)); memset(&a, 0, sizeof(a));
    a.endpoint_fd = out.endpoint_fd;
    int e = security(b, &a, CIUKI_SECURITY_QUERY_PEER, NULL, &peer);
    if (!e && a.result != out.endpoint_generation) e = -ESRCH;
    /* The kernel admitted the peer for this session; the desktop still
     * serves only its own user (a REMOTE session of the same account). */
    if (!e && (peer.uid != b->uid || b->uid == CIUKI_UID_INVALID)) e = -EACCES;
    struct bridge_client *slot = NULL;
    for (unsigned i = 0; !e && i < DESK_BRIDGE_CLIENTS && !slot; i++) if (b->clients[i].fd < 0) slot = &b->clients[i];
    if (!e && !slot) e = -EBUSY;
    if (e) {
        note(b, "[desktop] console bridge refused uid=%u pid=%u error=%d", (unsigned)peer.uid, (unsigned)out.peer_pid, e);
        b->io.sys->close(b->io.sys->ctx, out.endpoint_fd);
        return 1;
    }
    *slot = (struct bridge_client){.fd = out.endpoint_fd, .pid = out.peer_pid, .uid = peer.uid, .generation = out.endpoint_generation};
    return 1;
}
static int read_one(struct desk_bridge *b, unsigned index)
{
    struct bridge_client *c = &b->clients[index];
    struct ciuki_message m; memset(&m, 0, sizeof(m));
    int r = b->io.sys->recv(b->io.sys->ctx, c->fd, &m);
    if (r == -EAGAIN) return 0;
    for (unsigned k = 0; r == 1 && k < m.fd_count && k < 4; k++) if (m.fds[k] >= 0) b->io.sys->close(b->io.sys->ctx, m.fds[k]);
    const uint8_t *h = m.data;
    uint32_t bytes = r == 1 && m.length >= 64 ? rd32(h + 36) : 0;
    /* One CSC1 request frame of exactly one desk_bridge_request, in order. */
    if (r != 1 || m.fd_count || m.length < 64 || rd32(h) != CSC1 || rd32(h + 4) != 1 || rd32(h + 8) != 64 ||
        rd32(h + 12) != CIUKI_SECURITY_SERVICE_DESKTOP || rd32(h + 20) != 1 || bytes > CIUKI_SECURITY_SERVICE_FRAGMENT_MAX ||
        m.length != 64 + bytes || rd32(h + 52) != sizeof(struct desk_bridge_request) || rd32(h + 56) != c->got ||
        bytes > sizeof(c->body) - c->got || (c->got && memcmp(h + 16, c->header + 16, 16))) {
        client_close(b, c);
        return 1;
    }
    if (!c->got) memcpy(c->header, h, 64);
    memcpy(c->body + c->got, h + 64, bytes); c->got += bytes;
    if (c->got < sizeof(c->body)) return 1;
    c->got = 0;
    struct desk_bridge_request q; memcpy(&q, c->body, sizeof(q));
    int e = rd32(c->header + 16) == q.op ? desk_bridge_validate(&q) : -EINVAL;
    /* fx-sshfix L5: nothing while the console is locked or at the logon
     * screen, the worker's own operations (FONTS) included. */
    if (!e && b->io.available) e = b->io.available(b->io.ctx);
    if (e) { refuse(b, c, &q, e); return 1; }
    if (b->io.worker_ops & (1u << q.op)) {
        struct desk_bridge_reply reply; memset(&reply, 0, sizeof(reply));
        b->io.apply(b->io.ctx, &q, &reply);
        reply.magic = DESK_BRIDGE_MAGIC; reply.version = DESK_BRIDGE_VERSION; reply.op = q.op; reply.serial = q.serial;
        send_reply(b, c->fd, c->header, &reply);
        note(b, "[desktop] console bridge %s uid=%u pid=%u result=%d", desk_bridge_op_name(q.op), (unsigned)c->uid, (unsigned)c->pid, (int)reply.result);
        return 1;
    }
    pthread_mutex_lock(&b->lock);
    struct bridge_item *it = NULL;
    for (unsigned i = 0; i < DESK_BRIDGE_QUEUE && !it; i++) if (b->items[i].state == ITEM_FREE) it = &b->items[i];
    if (it) {
        memset(it, 0, sizeof(*it));
        it->state = ITEM_QUEUED; it->client = index; it->fd = c->fd; it->pid = c->pid; it->uid = c->uid; it->q = q;
        if (!++b->tokens) b->tokens = 1;
        it->token = b->tokens;
        memcpy(it->header, c->header, 64);
        c->busy = 1;
    }
    pthread_mutex_unlock(&b->lock);
    if (!it) refuse(b, c, &q, -EBUSY);
    else if (b->io.wake) b->io.wake(b->io.ctx);
    return 1;
}
static int reply_done(struct desk_bridge *b)
{
    int done = 0;
    uint64_t now = now_ms();
    pthread_mutex_lock(&b->lock);
    for (unsigned i = 0; i < DESK_BRIDGE_QUEUE; i++) {
        struct bridge_item *it = &b->items[i];
        /* fx-sshfix L6: a deferred launch that never completed. */
        if (it->state == ITEM_WAITING && now - it->waiting_since >= DESK_BRIDGE_DEFER_MS) { it->r.result = -ETIMEDOUT; it->state = ITEM_DONE; }
        if (it->state != ITEM_DONE) continue;
        struct bridge_client *c = &b->clients[it->client];
        if (c->fd == it->fd && c->pid == it->pid) { send_reply(b, c->fd, it->header, &it->r); c->busy = 0; }
        note(b, "[desktop] console bridge %s uid=%u pid=%u result=%d", desk_bridge_op_name(it->q.op), (unsigned)it->uid, (unsigned)it->pid, (int)it->r.result);
        it->state = ITEM_FREE; done++;
    }
    pthread_mutex_unlock(&b->lock);
    return done;
}
int desk_bridge_step(struct desk_bridge *b)
{
    if (!b) return 0;
    int done = 0;
    done += reply_done(b);
    for (int k = 0; b->listener >= 0 && k < (int)DESK_BRIDGE_CLIENTS && accept_one(b); k++) done++;
    /* Every fragment waiting on a connection, until it has a request queued. */
    for (unsigned i = 0; i < DESK_BRIDGE_CLIENTS; i++)
        for (unsigned k = 0; k < 8 && b->clients[i].fd >= 0 && !b->clients[i].busy; k++) {
            int r = read_one(b, i);
            if (!r) break;
            done += r;
        }
    return done;
}
unsigned desk_bridge_drain(struct desk_bridge *b)
{
    if (!b) return 0;
    unsigned applied = 0;
    for (unsigned i = 0; i < DESK_BRIDGE_QUEUE; i++) {
        pthread_mutex_lock(&b->lock);
        struct bridge_item *it = &b->items[i];
        int take = it->state == ITEM_QUEUED;
        struct desk_bridge_request q;
        if (take) { it->state = ITEM_APPLYING; q = it->q; }
        pthread_mutex_unlock(&b->lock);
        if (!take) continue;
        struct desk_bridge_reply r; memset(&r, 0, sizeof(r));
        r.magic = DESK_BRIDGE_MAGIC; r.version = DESK_BRIDGE_VERSION; r.op = q.op; r.serial = q.serial;
        /* fx-sshfix L5: the console may have been locked since the worker
         * read the request. */
        int refused = b->io.available ? b->io.available(b->io.ctx) : 0;
        if (refused) r.result = refused;
        else { b->applying = (int)i; b->io.apply(b->io.ctx, &q, &r); b->applying = -1; }
        r.magic = DESK_BRIDGE_MAGIC; r.version = DESK_BRIDGE_VERSION; r.op = q.op; r.serial = q.serial;
        pthread_mutex_lock(&b->lock);
        if (it->early) r.result = it->early_result;
        it->r = r;
        it->state = it->deferred && !it->early ? ITEM_WAITING : ITEM_DONE;
        if (it->state == ITEM_WAITING) it->waiting_since = now_ms();
        pthread_mutex_unlock(&b->lock);
        applied++;
    }
    return applied;
}
uint32_t desk_bridge_token(struct desk_bridge *b)
{
    if (!b || b->applying < 0) return 0;
    pthread_mutex_lock(&b->lock);
    uint32_t token = b->items[b->applying].token;
    pthread_mutex_unlock(&b->lock);
    return token;
}
void desk_bridge_defer(struct desk_bridge *b)
{
    if (!b || b->applying < 0) return;
    pthread_mutex_lock(&b->lock);
    b->items[b->applying].deferred = 1;
    pthread_mutex_unlock(&b->lock);
}
void desk_bridge_complete(struct desk_bridge *b, uint32_t token, int32_t result)
{
    if (!b || !token) return;
    /* The worker sends the reply at its next step (it polls every 100 ms
     * while a deferred launch waits, pending()). */
    pthread_mutex_lock(&b->lock);
    for (unsigned i = 0; i < DESK_BRIDGE_QUEUE; i++) {
        struct bridge_item *it = &b->items[i];
        if (it->token != token) continue;
        if (it->state == ITEM_WAITING) { it->r.result = result; it->state = ITEM_DONE; }
        else if (it->state == ITEM_APPLYING) { it->early = 1; it->early_result = result; }
        break;
    }
    pthread_mutex_unlock(&b->lock);
}
/* The worker's poll interval: 15 ms while a request waits for the frame
 * thread or its reply is ready, 100 ms while only a deferred launch waits,
 * 1 s when idle. */
static int pending(struct desk_bridge *b)
{
    int ms = 1000;
    pthread_mutex_lock(&b->lock);
    for (unsigned i = 0; i < DESK_BRIDGE_QUEUE; i++) {
        int state = b->items[i].state;
        if (state == ITEM_WAITING && ms > 100) ms = 100;
        else if (state != ITEM_FREE && state != ITEM_WAITING) ms = 15;
    }
    pthread_mutex_unlock(&b->lock);
    return ms;
}
static void *worker(void *arg)
{
    struct desk_bridge *b = arg;
    while (!__atomic_load_n(&b->stopping, __ATOMIC_ACQUIRE)) {
        int fds[1 + DESK_BRIDGE_CLIENTS]; unsigned n = desk_bridge_fds(b, fds, sizeof(fds) / sizeof(*fds));
        struct pollfd set[1 + DESK_BRIDGE_CLIENTS];
        for (unsigned i = 0; i < n; i++) { set[i].fd = fds[i]; set[i].events = POLLIN; set[i].revents = 0; }
        /* A queued request is answered within a frame or two of its drain;
         * idle, the worker sleeps on its descriptors. */
        if (poll(set, n, pending(b)) < 0 && errno != EINTR) { struct timespec t; t.tv_sec = 0; t.tv_nsec = 100000000; nanosleep(&t, NULL); }
        (void)desk_bridge_step(b);
    }
    return NULL;
}
int desk_bridge_start(struct desk_bridge *b)
{
    if (!b || b->listener < 0) return -EINVAL;
    if (b->thread_started) return 0;
    int e = pthread_create(&b->thread, NULL, worker, b);
    if (e) return -e;
    b->thread_started = 1;
    return 0;
}
void desk_bridge_destroy(struct desk_bridge *b)
{
    if (!b) return;
    if (b->thread_started) {
        __atomic_store_n(&b->stopping, 1, __ATOMIC_RELEASE);
        pthread_join(b->thread, NULL);
    }
    for (unsigned i = 0; i < DESK_BRIDGE_CLIENTS; i++) client_close(b, &b->clients[i]);
    if (b->listener >= 0) b->io.sys->close(b->io.sys->ctx, b->listener);
    pthread_mutex_destroy(&b->lock);
    free(b);
}
