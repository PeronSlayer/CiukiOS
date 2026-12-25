/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2: the console desktop's bridge service
 * (apps/desktop/console_bridge.c) on a fake call-101 and channel seam: the
 * listener registration (QUERY_SELF, SERVICE_LISTEN on service 7), a peer of
 * another uid refused at accept (and audited), a request of the session user
 * queued to the frame thread and applied there (desk_bridge_drain), its reply
 * sent with the request's serial, malformed requests refused without
 * reaching the frame thread, the worker-thread ops (FONTS), a full queue and
 * a closed connection.
 * fx-sshfix: L5 every request (FONTS on the worker thread included) refused
 * while the console is locked or at the logon screen, also when it locks
 * between the worker and the frame thread; L6 "shell-open" of an absolute
 * path or URL accepted, a deferred LAUNCH answered at its completion (also
 * one completed during apply), ETIMEDOUT for one that never completes. */
#include "../../../apps/desktop/console_bridge.h"
#include "../../../apps/logon/logon_proto.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define HAS(text, needle) do { if (!strstr(text, needle)) { fprintf(stderr, "missing [%s] in:\n%s\n", needle, text); assert(0); } } while (0)

/* Fake kernel: pending connections (peer uid, pid) and per-fd message queues. */
struct conn { int fd; uint32_t uid, pid, generation; struct ciuki_message in[8]; unsigned in_count; struct ciuki_message out[16]; unsigned out_count; int closed; };
static struct conn conns[8]; static unsigned conn_count, accepted;
static uint32_t self_uid = 1000, self_session = 7;
static int listen_calls, closes;
static char log_text[8192];
static unsigned applied; static struct desk_bridge_request last_applied;
static int locked;                 /* fx-sshfix L5: io.available answers EACCES */
static int defer_next, complete_inside; static uint32_t deferred_token;   /* fx-sshfix L6 */
static struct desk_bridge *bridge_under_test;
static int available(void *ctx) { (void)ctx; return locked ? -EACCES : 0; }

static struct conn *conn_fd(int fd) { for (unsigned i = 0; i < conn_count; i++) if (conns[i].fd == fd) return &conns[i]; return NULL; }
static int security(void *ctx, struct ciuki_security_args *a, const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes)
{
    (void)ctx; (void)in_bytes;
    if (a->operation == CIUKI_SECURITY_QUERY_SELF) {
        struct ciuki_credential c; memset(&c, 0, sizeof(c)); c.uid = self_uid; c.session_id = self_session; c.flags = CIUKI_CRED_INTERACTIVE;
        assert(out_bytes == 64); memcpy(out, &c, 64); return 0;
    }
    if (a->operation == CIUKI_SECURITY_SERVICE_LISTEN) {
        const struct ciuki_security_link *l = in; assert(l->service == CIUKI_SECURITY_SERVICE_DESKTOP);
        struct ciuki_security_link o; memset(&o, 0, sizeof(o)); o.service = CIUKI_SECURITY_SERVICE_DESKTOP; o.endpoint_fd = 3; o.server_role = CIUKI_SECURITY_ROLE_DESKTOP;
        memcpy(out, &o, 64); listen_calls++; return 0;
    }
    if (a->operation == CIUKI_SECURITY_SERVICE_ACCEPT) {
        if (accepted >= conn_count) return -EAGAIN;
        struct conn *c = &conns[accepted++];
        struct ciuki_security_link o; memset(&o, 0, sizeof(o));
        o.service = CIUKI_SECURITY_SERVICE_DESKTOP; o.endpoint_fd = c->fd; o.endpoint_generation = c->generation; o.peer_pid = c->pid; o.session_id = self_session;
        memcpy(out, &o, 64); return 0;
    }
    if (a->operation == CIUKI_SECURITY_QUERY_PEER) {
        struct conn *c = conn_fd(a->endpoint_fd); if (!c) return -EBADF;
        struct ciuki_credential cr; memset(&cr, 0, sizeof(cr)); cr.uid = c->uid; cr.session_id = 99; memcpy(out, &cr, 64);
        a->result = c->generation; return 0;
    }
    return -EINVAL;
}
static int send_(void *ctx, int fd, const struct ciuki_message *m)
{ (void)ctx; struct conn *c = conn_fd(fd); assert(c && c->out_count < 16); c->out[c->out_count++] = *m; return 0; }
static int recv_(void *ctx, int fd, struct ciuki_message *m)
{
    (void)ctx; struct conn *c = conn_fd(fd); if (!c) return -EBADF;
    if (!c->in_count) return c->closed ? 0 : -EAGAIN;
    *m = c->in[0]; memmove(c->in, c->in + 1, --c->in_count * sizeof(*m)); return 1;
}
static int wait_(void *ctx, int fd, unsigned ms) { (void)ctx; (void)fd; (void)ms; return 0; }
static int close_(void *ctx, int fd) { (void)ctx; closes++; struct conn *c = conn_fd(fd); if (c) c->fd = -100 - fd; return 0; }
static uint64_t now_(void *ctx) { (void)ctx; return 0; }
static const struct lgn_client_sys sys = {NULL, security, send_, recv_, wait_, close_, now_};

static void apply(void *ctx, const struct desk_bridge_request *q, struct desk_bridge_reply *r)
{
    (void)ctx; applied++; last_applied = *q;
    if (q->op == DESK_BRIDGE_LAUNCH && defer_next) {
        /* As the desktop: the spawn or the shell open is still running. */
        deferred_token = desk_bridge_token(bridge_under_test); assert(deferred_token);
        desk_bridge_defer(bridge_under_test); r->result = 0; defer_next = 0;
        if (complete_inside) { desk_bridge_complete(bridge_under_test, deferred_token, 555); complete_inside = 0; }
        return;
    }
    if (q->op == DESK_BRIDGE_LAUNCH) r->result = 444;
    else if (q->op == DESK_BRIDGE_FONTS) { strcpy(r->text, "Arial\tarial.ttf\n"); r->values[1] = 1; r->result = 0; }
    else r->result = 0;
}
static void log_line(void *ctx, const char *line) { (void)ctx; strncat(log_text, line, sizeof(log_text) - strlen(log_text) - 2); strcat(log_text, "\n"); }

static struct conn *connect_peer(uint32_t uid, uint32_t pid)
{
    struct conn *c = &conns[conn_count]; memset(c, 0, sizeof(*c));
    c->fd = 10 + (int)conn_count; c->uid = uid; c->pid = pid; c->generation = 5 + conn_count; conn_count++;
    return c;
}
static void wr32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
/* The CSC1 frames lgn_client_call sends (and the kernel delivers in 192-byte fragments). */
static void queue_request(struct conn *c, uint32_t op, uint32_t serial, const char *program, const char *argument)
{
    struct desk_bridge_request q; memset(&q, 0, sizeof(q));
    q.magic = DESK_BRIDGE_MAGIC; q.version = DESK_BRIDGE_VERSION; q.op = op; q.serial = serial;
    if (program) snprintf(q.program, sizeof(q.program), "%s", program);
    if (argument) snprintf(q.argument, sizeof(q.argument), "%s", argument);
    for (uint32_t at = 0; at < sizeof(q);) {
        uint32_t take = sizeof(q) - at > 192 ? 192 : sizeof(q) - at;
        struct ciuki_message m; memset(&m, 0, sizeof(m)); uint8_t *h = m.data;
        wr32(h, 0x31435343u); wr32(h + 4, 1); wr32(h + 8, 64); wr32(h + 12, CIUKI_SECURITY_SERVICE_DESKTOP); wr32(h + 16, op); wr32(h + 20, 1);
        wr32(h + 24, serial); wr32(h + 32, c->generation); wr32(h + 36, take); wr32(h + 52, sizeof(q)); wr32(h + 56, at);
        memcpy(h + 64, (const uint8_t *)&q + at, take); m.length = 64 + take; m.sender_pid = c->pid;
        c->in[c->in_count++] = m; at += take;
    }
}
/* Reply number `index` (two fragments each). */
static struct desk_bridge_reply reply_of(struct conn *c, unsigned index)
{
    struct desk_bridge_reply r; uint8_t *body = (uint8_t *)&r; uint32_t got = 0;
    for (unsigned k = 2 * index; k < 2 * index + 2; k++) {
        assert(k < c->out_count); const uint8_t *h = c->out[k].data;
        assert(rd32(h) == 0x31435343u && rd32(h + 20) == 2 && rd32(h + 32) == c->generation && rd32(h + 52) == sizeof(r) && rd32(h + 56) == got);
        uint32_t bytes = rd32(h + 36); assert(bytes <= 192 && c->out[k].length == 64 + bytes);
        memcpy(body + got, h + 64, bytes); got += bytes;
    }
    assert(got == sizeof(r));
    return r;
}

int main(void)
{
    struct desk_bridge_request trace={.magic=DESK_BRIDGE_MAGIC,.version=DESK_BRIDGE_VERSION,
        .op=DESK_BRIDGE_ANIMATION_TRACE,.values={256}};
    assert(!desk_bridge_validate(&trace));
    trace.values[0]=257; assert(desk_bridge_validate(&trace)==-EINVAL);
    trace.values[0]=0; assert(!desk_bridge_validate(&trace));
    trace.values[1]=1; assert(desk_bridge_validate(&trace)==-EINVAL);
    trace.values[1]=0; trace.argument[0]='x'; assert(desk_bridge_validate(&trace)==-EINVAL);
    assert(!strcmp(desk_bridge_op_name(DESK_BRIDGE_ANIMATION_TRACE),"animation-trace"));
    struct desk_bridge_io io = {.sys = &sys, .apply = apply, .log = log_line, .worker_ops = 1u << DESK_BRIDGE_FONTS,
                                .available = available};
    struct desk_bridge *b = desk_bridge_create(&io); assert(b);
    bridge_under_test = b;
    assert(!desk_bridge_token(b));   /* outside apply() */
    assert(!desk_bridge_listen(b) && listen_calls == 1 && desk_bridge_uid(b) == 1000);
    HAS(log_text, "console bridge listening uid=1000");

    /* Another user's process is refused at accept, before any request. */
    struct conn *stranger = connect_peer(1001, 61);
    queue_request(stranger, DESK_BRIDGE_LAUNCH, 1, "notepad", NULL);
    (void)desk_bridge_step(b);
    assert(stranger->fd < 0 && !applied); HAS(log_text, "console bridge refused uid=1001 pid=61 error=-13");

    /* The session user's LAUNCH reaches the frame thread, then the reply. */
    struct conn *mine = connect_peer(1000, 70);
    queue_request(mine, DESK_BRIDGE_LAUNCH, 9, "ciukgame", "/Documents/save.dat");
    (void)desk_bridge_step(b);
    assert(!applied && !mine->out_count);   /* queued: only the frame thread applies */
    assert(desk_bridge_drain(b) == 1 && applied == 1 && last_applied.op == DESK_BRIDGE_LAUNCH && !strcmp(last_applied.program, "ciukgame"));
    (void)desk_bridge_step(b);
    struct desk_bridge_reply r = reply_of(mine, 0);
    assert(r.magic == DESK_BRIDGE_MAGIC && r.serial == 9 && r.op == DESK_BRIDGE_LAUNCH && r.result == 444);
    HAS(log_text, "console bridge launch uid=1000 pid=70 result=444");

    /* Malformed requests never reach the frame thread. */
    queue_request(mine, DESK_BRIDGE_LAUNCH, 10, "../../bin/sh", NULL);
    queue_request(mine, DESK_BRIDGE_OPS, 11, NULL, NULL);
    (void)desk_bridge_step(b);
    assert(applied == 1 && desk_bridge_drain(b) == 0);
    assert(reply_of(mine, 1).result == -EINVAL && reply_of(mine, 2).result == -EINVAL);
    struct desk_bridge_request bad; memset(&bad, 0, sizeof(bad)); bad.magic = DESK_BRIDGE_MAGIC; bad.version = DESK_BRIDGE_VERSION; bad.op = DESK_BRIDGE_VOLUME; bad.values[0] = 101;
    assert(desk_bridge_validate(&bad) == -EINVAL);
    bad.op = DESK_BRIDGE_POWER; bad.values[0] = 9; assert(desk_bridge_validate(&bad) == -EINVAL);
    bad.values[0] = DESK_BRIDGE_POWER_HIBERNATE; assert(!desk_bridge_validate(&bad));
    /* fx-sshfix round 3: FORCE (SHUTDOWN /F) with Stand by or Hibernate only. */
    bad.values[1] = DESK_BRIDGE_POWER_FORCE; assert(!desk_bridge_validate(&bad));
    bad.values[0] = DESK_BRIDGE_POWER_STANDBY; assert(!desk_bridge_validate(&bad));
    bad.values[0] = DESK_BRIDGE_POWER_LOGOFF; assert(desk_bridge_validate(&bad) == -EINVAL);
    bad.values[0] = DESK_BRIDGE_POWER_STANDBY; bad.values[1] = 2; assert(desk_bridge_validate(&bad) == -EINVAL);
    bad.values[1] = 0;

    /* A worker-thread op (FONTS) is answered at once, without the frame thread. */
    mine->out_count = 0;
    queue_request(mine, DESK_BRIDGE_FONTS, 12, NULL, NULL);
    (void)desk_bridge_step(b);
    r = reply_of(mine, 0); assert(r.serial == 12 && !r.result && strstr(r.text, "Arial") && applied == 2);

    /* fx-sshfix L5: locked or at the logon screen: every request refused,
     * the worker's FONTS included (old code: FONTS was served before the
     * lock check), nothing reaches the frame thread. */
    mine->out_count = 0; locked = 1; unsigned before = applied;
    queue_request(mine, DESK_BRIDGE_FONTS, 13, NULL, NULL);
    queue_request(mine, DESK_BRIDGE_LAUNCH, 14, "ciukgame", NULL);
    queue_request(mine, DESK_BRIDGE_QUERY, 15, NULL, NULL);
    (void)desk_bridge_step(b);
    assert(applied == before && !desk_bridge_drain(b));
    assert(reply_of(mine, 0).result == -EACCES && reply_of(mine, 1).result == -EACCES && reply_of(mine, 2).result == -EACCES);
    HAS(log_text, "console bridge fonts uid=1000 pid=70 result=-13");
    /* Locked between the worker and the frame thread: refused at the drain. */
    mine->out_count = 0; locked = 0;
    queue_request(mine, DESK_BRIDGE_LAUNCH, 16, "ciukgame", NULL);
    (void)desk_bridge_step(b);
    locked = 1; assert(desk_bridge_drain(b) == 1 && applied == before); locked = 0;
    (void)desk_bridge_step(b); assert(reply_of(mine, 0).result == -EACCES);

    /* fx-sshfix L6: shell-open of an absolute path or URL (the desktop's
     * double-click path); a relative path, an empty one or another scheme
     * is refused before the frame thread. */
    struct desk_bridge_request open; memset(&open, 0, sizeof(open)); open.magic = DESK_BRIDGE_MAGIC; open.version = DESK_BRIDGE_VERSION; open.op = DESK_BRIDGE_LAUNCH;
    strcpy(open.program, DESK_BRIDGE_SHELL_OPEN);
    static const char *const good[] = {"/Documents/Desktop/DOOM.lnk", "C:\\GAMES\\DOOM\\DOOM.EXE", "d:/setup.exe", "https://example.org/", "/Documents/letter.txt"};
    static const char *const bad_paths[] = {"", "DOOM.EXE", "games/doom.lnk", "C:", "ftp://x/", "/Documents/a\tb"};
    for (unsigned i = 0; i < sizeof(good) / sizeof(*good); i++) { snprintf(open.argument, sizeof(open.argument), "%s", good[i]); assert(!desk_bridge_validate(&open)); }
    for (unsigned i = 0; i < sizeof(bad_paths) / sizeof(*bad_paths); i++) {
        snprintf(open.argument, sizeof(open.argument), "%s", bad_paths[i]);
        if (i == 5) open.argument[11] = '\t';
        assert(desk_bridge_validate(&open) == -EINVAL);
    }
    /* A deferred LAUNCH is answered when it completes, with its pid. */
    mine->out_count = 0; before = applied;
    defer_next = 1;
    queue_request(mine, DESK_BRIDGE_LAUNCH, 17, DESK_BRIDGE_SHELL_OPEN, "/Documents/Desktop/DOOM.lnk");
    (void)desk_bridge_step(b);
    assert(desk_bridge_drain(b) == 1 && applied == before + 1 && !strcmp(last_applied.argument, "/Documents/Desktop/DOOM.lnk"));
    (void)desk_bridge_step(b); assert(!mine->out_count);   /* waiting */
    desk_bridge_complete(b, deferred_token + 1000, 1);      /* another token: ignored */
    (void)desk_bridge_step(b); assert(!mine->out_count);
    desk_bridge_complete(b, deferred_token, 812);
    (void)desk_bridge_step(b); r = reply_of(mine, 0); assert(r.serial == 17 && r.result == 812);
    HAS(log_text, "console bridge launch uid=1000 pid=70 result=812");
    desk_bridge_complete(b, deferred_token, 9);              /* late: nothing */
    /* Completed inside apply() (a launch that finished at once). */
    mine->out_count = 0; defer_next = 1; complete_inside = 1;
    queue_request(mine, DESK_BRIDGE_LAUNCH, 18, "ciukgame", NULL);
    (void)desk_bridge_step(b); assert(desk_bridge_drain(b) == 1);
    (void)desk_bridge_step(b); assert(reply_of(mine, 0).result == 555);
    /* One that never completes: ETIMEDOUT within the client's timeout. */
    mine->out_count = 0; defer_next = 1;
    queue_request(mine, DESK_BRIDGE_LAUNCH, 19, "ciukgame", NULL);
    (void)desk_bridge_step(b); assert(desk_bridge_drain(b) == 1);
    (void)desk_bridge_step(b); assert(!mine->out_count);
    struct timespec pause = {0, 0}; pause.tv_sec = DESK_BRIDGE_DEFER_MS / 1000; pause.tv_nsec = (long)(DESK_BRIDGE_DEFER_MS % 1000) * 1000000L + 20000000L;
    if (pause.tv_nsec >= 1000000000L) { pause.tv_sec++; pause.tv_nsec -= 1000000000L; }
    nanosleep(&pause, NULL);
    (void)desk_bridge_step(b); assert(reply_of(mine, 0).result == -ETIMEDOUT);
    desk_bridge_complete(b, deferred_token, 1);              /* too late: ignored */

    /* A closed connection is dropped. */
    mine->closed = 1; (void)desk_bridge_step(b); assert(mine->fd < 0);

    desk_bridge_destroy(b);
    assert(closes >= 3);
    printf("%s", log_text);
    puts("console-bridge: PASS");
    return 0;
}
