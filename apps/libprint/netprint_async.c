/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 21: see netprint_async.h. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "netprint_async.h"
#include "print.h"
#include <errno.h>
#include <pthread.h>
#include <string.h>

enum cmd { CMD_NONE, CMD_OPEN, CMD_WRITE, CMD_CLOSE, CMD_ABORT };
struct as_slot {
    int used, started, exited, abandon, lost, released;
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    enum cmd cmd;                  /* in flight or waiting for the thread */
    enum cmd done_cmd;             /* the finished one whose result has not been taken */
    int done, result, error;
    int inner;                     /* the inner handle, -1 until the open finished */
    int inner_failed;              /* the open failed: the result of the first write */
    size_t n;
    char target[CP_PATH];
    unsigned char buf[CP_ASYNC_BUFFER];
};
static struct as_slot slots[CP_ASYNC_SLOTS];
static pthread_mutex_t table = PTHREAD_MUTEX_INITIALIZER;
static const struct cp_net_backend *inner;
static void (*wake_fn)(void *);
static void *wake_ctx;
static struct cp_net_backend backend;
static int inited;

static void finish(struct as_slot *s, int result, int error)
{
    s->result = result; s->error = error; s->done = 1; s->done_cmd = s->cmd; s->cmd = CMD_NONE;
}
static void *helper(void *v)
{
    struct as_slot *s = v;
    pthread_mutex_lock(&s->lock);
    for (;;) {
        while (s->cmd == CMD_NONE && !s->abandon) pthread_cond_wait(&s->cond, &s->lock);
        if (s->cmd == CMD_NONE && s->abandon) break;
        enum cmd cmd = s->cmd;
        char target[CP_PATH]; unsigned char buf[CP_ASYNC_BUFFER]; size_t n = s->n; int h = s->inner;
        memcpy(target, s->target, sizeof(target));
        if (cmd == CMD_WRITE) memcpy(buf, s->buf, n);
        pthread_mutex_unlock(&s->lock);
        int r = 0, e = 0;
        errno = 0;
        switch (cmd) {
        case CMD_OPEN: r = inner->open(inner->ctx, target); e = r < 0 ? (errno ? errno : EIO) : 0; break;
        case CMD_WRITE: r = inner->write(inner->ctx, h, buf, n); e = r < 0 ? (errno ? errno : EIO) : 0; break;
        case CMD_CLOSE: r = inner->close(inner->ctx, h); e = r < 0 ? (errno ? errno : EIO) : 0; break;
        default: break;
        }
        pthread_mutex_lock(&s->lock);
        if (cmd == CMD_OPEN) { if (r >= 0) s->inner = r; else s->inner_failed = 1; }
        if (cmd == CMD_CLOSE) s->inner = -1;               /* the inner handle is gone whatever the result */
        if (cmd == CMD_WRITE && r < 0) s->lost = e == ENOTCONN || e == ECONNRESET || e == ETIMEDOUT || e == EPIPE || e == ECANCELED;
        finish(s, r, e);
        pthread_mutex_unlock(&s->lock);
        if (wake_fn) wake_fn(wake_ctx);
        pthread_mutex_lock(&s->lock);
        if (s->abandon || cmd == CMD_CLOSE) break;
    }
    int h = s->inner; int lost = s->lost; char target[CP_PATH]; memcpy(target, s->target, sizeof(target));
    s->inner = -1;
    pthread_mutex_unlock(&s->lock);
    if (h >= 0) inner->abort(inner->ctx, h, target, lost);
    pthread_mutex_lock(&s->lock);
    s->exited = 1;
    pthread_mutex_unlock(&s->lock);
    if (wake_fn) wake_fn(wake_ctx);
    return NULL;
}
/* A slot whose thread has finished is joined and reusable. table is held. */
static void reap(struct as_slot *s)
{
    if (!s->used || !s->started) return;
    pthread_mutex_lock(&s->lock); int gone = s->exited && s->released; pthread_mutex_unlock(&s->lock);
    if (!gone) return;
    pthread_join(s->thread, NULL);
    pthread_mutex_destroy(&s->lock); pthread_cond_destroy(&s->cond);
    memset(s, 0, sizeof(*s));
}
static struct as_slot *by_handle(int h)
{
    if (h < 0 || (unsigned)h >= CP_ASYNC_SLOTS) return NULL;
    return slots[h].used && !slots[h].released ? &slots[h] : NULL;     /* a closed or abandoned connection is gone for its caller */
}
static int as_open(void *ctx, const char *target)
{
    (void)ctx;
    if (!target || strlen(target) >= CP_PATH) { errno = EINVAL; return -1; }
    pthread_mutex_lock(&table);
    struct as_slot *s = NULL;
    for (unsigned i = 0; i < CP_ASYNC_SLOTS; i++) reap(&slots[i]);
    for (unsigned i = 0; i < CP_ASYNC_SLOTS && !s; i++) if (!slots[i].used) s = &slots[i];
    if (!s) { pthread_mutex_unlock(&table); errno = EBUSY; return -1; }
    memset(s, 0, sizeof(*s));
    s->used = 1; s->inner = -1; s->cmd = CMD_OPEN;
    strcpy(s->target, target);
    pthread_mutex_init(&s->lock, NULL); pthread_cond_init(&s->cond, NULL);
    pthread_attr_t attr; pthread_attr_init(&attr); pthread_attr_setstacksize(&attr, 128u * 1024u);
    int e = pthread_create(&s->thread, &attr, helper, s);
    pthread_attr_destroy(&attr);
    if (e) {
        pthread_mutex_destroy(&s->lock); pthread_cond_destroy(&s->cond); memset(s, 0, sizeof(*s));
        pthread_mutex_unlock(&table); errno = EAGAIN; return -1;
    }
    s->started = 1;
    int h = (int)(s - slots);
    pthread_mutex_unlock(&table);
    return h;
}
/* Starts `cmd` on an idle connection (s->lock held). */
static void start(struct as_slot *s, enum cmd cmd) { s->cmd = cmd; s->done = 0; pthread_cond_signal(&s->cond); }
static int as_write(void *ctx, int h, const void *data, size_t n)
{
    (void)ctx;
    struct as_slot *s = by_handle(h);
    if (!s || (n && !data)) { errno = EBADF; return -1; }
    if (n > CP_ASYNC_BUFFER) n = CP_ASYNC_BUFFER;
    pthread_mutex_lock(&s->lock);
    int rv;
    if (s->cmd != CMD_NONE) rv = CP_NET_PENDING;                                   /* the helper is still on the open or the last write */
    else if (s->done && s->done_cmd == CMD_OPEN) {
        s->done = 0;
        if (s->inner_failed) { errno = s->error; rv = -1; goto out; }              /* the open's result */
        goto begin;
    } else if (s->done && s->done_cmd == CMD_WRITE) {
        s->done = 0;
        if (s->result < 0) { errno = s->error; rv = -1; }
        else if (n != s->n || memcmp(s->buf, data, n)) { errno = EIO; rv = -1; }   /* not the data that was handed over: never claim it */
        else rv = s->result;
    } else {
begin:
        if (s->inner_failed) { errno = s->error ? s->error : EIO; rv = -1; goto out; }
        if (!n) { rv = 0; goto out; }
        memcpy(s->buf, data, n); s->n = n; start(s, CMD_WRITE); rv = CP_NET_PENDING;
    }
out:
    pthread_mutex_unlock(&s->lock);
    return rv;
}
static int as_close(void *ctx, int h)
{
    (void)ctx;
    struct as_slot *s = by_handle(h);
    if (!s) { errno = EBADF; return -1; }
    pthread_mutex_lock(&s->lock);
    int rv;
    if (s->cmd != CMD_NONE) rv = CP_NET_PENDING;
    else if (s->done && s->done_cmd == CMD_CLOSE) {
        s->done = 0;
        if (s->result < 0) { errno = s->error; rv = -1; } else rv = s->result;
        s->abandon = 1; s->released = 1; pthread_cond_signal(&s->cond);          /* the thread ends; the slot is reaped by the next open */
    } else if (s->done && s->done_cmd == CMD_OPEN && s->inner_failed) { s->done = 0; errno = s->error; rv = -1; s->released = 1; s->abandon = 1; pthread_cond_signal(&s->cond); }
    else { s->done = 0; start(s, CMD_CLOSE); rv = CP_NET_PENDING; }
    pthread_mutex_unlock(&s->lock);
    return rv;
}
static void as_abort(void *ctx, int h, const char *target, int lost)
{
    (void)ctx; (void)target;
    struct as_slot *s = by_handle(h);
    if (!s) return;
    pthread_mutex_lock(&s->lock);
    if (lost) s->lost = 1;
    s->abandon = 1; s->released = 1;                                             /* the thread abandons the inner connection after its current operation */
    pthread_cond_signal(&s->cond);
    pthread_mutex_unlock(&s->lock);
}
const struct cp_net_backend *cp_net_async(const struct cp_net_backend *in, void (*wake)(void *), void *ctx)
{
    inner = in; wake_fn = wake; wake_ctx = ctx; inited = 1;
    backend = (struct cp_net_backend){ NULL, as_open, as_write, as_close, as_abort };
    return &backend;
}
void cp_net_async_shutdown(void)
{
    if (!inited) return;
    for (unsigned i = 0; i < CP_ASYNC_SLOTS; i++) {
        struct as_slot *s = &slots[i];
        pthread_mutex_lock(&table);
        if (s->used && s->started) {
            pthread_mutex_lock(&s->lock); s->abandon = 1; pthread_cond_signal(&s->cond); pthread_mutex_unlock(&s->lock);
            pthread_join(s->thread, NULL);
            pthread_mutex_destroy(&s->lock); pthread_cond_destroy(&s->cond);
            memset(s, 0, sizeof(*s));
        }
        pthread_mutex_unlock(&table);
    }
}
unsigned cp_net_async_busy(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < CP_ASYNC_SLOTS; i++) {
        struct as_slot *s = &slots[i];
        if (!s->used || !s->started) continue;
        pthread_mutex_lock(&s->lock); if (s->cmd != CMD_NONE) n++; pthread_mutex_unlock(&s->lock);
    }
    return n;
}
