/* SPDX-License-Identifier: MIT
 * Network print provider for the spooler (provider.h), fx-netprint.
 *
 * Windows 98 prints to \\server\printer through its network redirector:
 * the spooler opens the UNC printer, the redirector creates a remote spool
 * file (SMB_COM_OPEN_PRINT_FILE, MS-CIFS 2.2.4.67), data travels with
 * WRITE_ANDX and closing the file queues the job on the server (MS-CIFS
 * 2.2.4.69 recommends SMB_COM_CLOSE). An unavailable printer keeps the job
 * on this computer (deferred printing, Resource Kit chapter 11) and the
 * spooler retries it. The redirector is the kernel network provider
 * (docs/design/network-provider-contract.md): it owns the session's
 * credentials, device-less printer connections and reconnection, so this
 * provider never sees a password.
 *
 * Delivery state. A remote spool file exists only while its connection
 * lives; a server discards an unfinished one when the session ends. This
 * process therefore keeps the open remote copy per (queue, token, copy)
 * with its acknowledged byte count. A write at an offset this process can
 * no longer continue answers CP_NETWORK_RESTART and the spooler resends the
 * copy from byte 0; a repeated write of acknowledged bytes is accepted
 * again without retransmission. After the server queues a copy the job
 * folder records (token, copy) in network-done, so a repeated write or
 * finish of that copy after a worker restart does not print it twice. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "netprint.h"
#include "print.h"
#include "provider.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#if defined(__i386__)
#include <ciuki/abi.h>
extern int ciuki_devctl(int, uint32_t, void *, uint32_t);
#endif

const int cp_network_provider = 1;

#define NETPRINT_SLOTS 4u
#define DONE_MAGIC 0x444e504eu
struct remote {
    int used, handle;
    unsigned id, copy;
    uint32_t token[4], sent;
    char queue[CP_PATH], target[CP_PATH];
};
struct done_record { uint32_t magic, token[4], copy; };
static struct remote slots[NETPRINT_SLOTS];

#if defined(__i386__)
/* Canonical backend: ordinary descriptors on the session's redirector. */
static int native_open(void *ctx, const char *target)
{ (void)ctx; return open(target, O_WRONLY); }
static int native_write(void *ctx, int h, const void *data, size_t n)
{
    (void)ctx;
    for (;;) { ssize_t k = write(h, data, n); if (k < 0 && errno == EINTR) continue; return k < 0 ? -1 : (int)k; }
}
static int native_close(void *ctx, int h) { (void)ctx; return close(h); }
/* Closing would queue the partial file. A force disconnect of the
 * device-less printer connection ends its tree; the server discards the
 * unfinished spool file (WNetCancelConnection2 with fForce). */
static void native_abort(void *ctx, int h, const char *target, int lost)
{
    (void)ctx;
    if (!lost) {
        struct ciuki_network_mapping q;
        memset(&q, 0, sizeof(q));
        q.version = CIUKI_NETWORK_VERSION; q.size = sizeof(q);
        q.operation = CIUKI_NETWORK_DISCONNECT; q.flags = CIUKI_NETWORK_FORCE;
        snprintf(q.target, sizeof(q.target), "%s", target);
        int fd = open("/dev/net", O_RDONLY);
        if (fd >= 0) { (void)ciuki_devctl(fd, NET_PROVIDER_CONTROL, &q, sizeof(q)); close(fd); }
    }
    close(h);
}
static const struct cp_net_backend native = { NULL, native_open, native_write, native_close, native_abort };
static const struct cp_net_backend *backend = &native;
void cp_network_backend(const struct cp_net_backend *b) { backend = b ? b : &native; }
const struct cp_net_backend *cp_network_backend_current(void) { return backend; }
#else
/* Host builds have no redirector; fixtures install the kernel router. */
static const struct cp_net_backend *backend;
void cp_network_backend(const struct cp_net_backend *b) { backend = b; }
const struct cp_net_backend *cp_network_backend_current(void) { return backend; }
#endif

/* The provider router retires a connection on these (network_provider.c
 * result()); nothing remains on the server to withdraw. */
static int transport_lost(int e)
{
    switch (e) {
    case ENOTCONN: case ECONNRESET: case ETIMEDOUT: case EPIPE: case ENETDOWN: case EHOSTUNREACH: case EINTR:
#ifdef ECONNABORTED
    case ECONNABORTED:
#endif
#ifdef ENETUNREACH
    case ENETUNREACH:
#endif
#ifdef ECANCELED
    case ECANCELED:
#endif
        return 1;
    default:
        return 0;
    }
}
static int same_job(const struct remote *s, const struct cp_network_job *j)
{ return s->used && s->id == j->id && !memcmp(s->token, j->token, sizeof(s->token)) && !strcmp(s->queue, j->queue); }
static struct remote *find(const struct cp_network_job *j)
{
    for (unsigned i = 0; i < NETPRINT_SLOTS; i++) if (same_job(&slots[i], j) && slots[i].copy == j->copy) return &slots[i];
    return NULL;
}
static void drop(struct remote *s, int error)
{
    if (s->handle >= 0) backend->abort(backend->ctx, s->handle, s->target, transport_lost(error));
    memset(s, 0, sizeof(*s)); s->handle = -1;
}
static int done_path(const struct cp_network_job *j, char *out, size_t n, const char *leaf)
{
    int k = snprintf(out, n, "%s/j%03u/%s", j->queue, j->id, leaf);
    if (k < 0 || (size_t)k >= n) { errno = ENAMETOOLONG; return -1; }
    return 0;
}
static int delivered(const struct cp_network_job *j)
{
    char p[CP_PATH + 64]; struct done_record d;
    if (done_path(j, p, sizeof(p), "network-done")) return 0;
    int fd = open(p, O_RDONLY); if (fd < 0) return 0;
    ssize_t k = read(fd, &d, sizeof(d)); close(fd);
    return k == (ssize_t)sizeof(d) && d.magic == DONE_MAGIC && d.copy == j->copy && !memcmp(d.token, j->token, sizeof(d.token));
}
/* Best effort: the server has already queued the copy. */
static void mark_delivered(const struct cp_network_job *j)
{
    char p[CP_PATH + 64], tmp[CP_PATH + 64];
    struct done_record d = { DONE_MAGIC, { j->token[0], j->token[1], j->token[2], j->token[3] }, j->copy };
    if (done_path(j, p, sizeof(p), "network-done") || done_path(j, tmp, sizeof(tmp), "network-done.tmp")) return;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600); if (fd < 0) return;
    int ok = write(fd, &d, sizeof(d)) == (ssize_t)sizeof(d) && !fsync(fd);
    if (close(fd)) ok = 0;
    if (!ok) { unlink(tmp); return; }
    unlink(p); /* FAT rename does not replace */
    if (rename(tmp, p)) unlink(tmp);
}
void cp_network_abandon(void)
{
    for (unsigned i = 0; i < NETPRINT_SLOTS; i++) if (slots[i].used) drop(&slots[i], 0);
}
static int usable(const struct cp_network_job *j)
{
    if (!backend) { errno = ENETDOWN; return 0; }
    if (!j || !j->queue || !j->target || strlen(j->queue) >= CP_PATH || strlen(j->target) >= CP_PATH) { errno = EINVAL; return 0; }
    return 1;
}

int cp_network_write(const struct cp_network_job *j, uint32_t offset, const void *data, size_t n)
{
    if (!usable(j) || (n && !data)) return -1;
    if (n > INT_MAX / 2) n = INT_MAX / 2;
    struct remote *s = find(j);
    if (!s) {
        if (delivered(j)) return (int)n;      /* already queued remotely */
        if (offset) return CP_NETWORK_RESTART; /* its remote file is gone */
        /* A later copy, or the same document after Restart, replaces any
         * earlier unfinished copy of this job. */
        for (unsigned i = 0; i < NETPRINT_SLOTS; i++) if (same_job(&slots[i], j)) drop(&slots[i], 0);
        for (unsigned i = 0; i < NETPRINT_SLOTS && !s; i++) if (!slots[i].used) s = &slots[i];
        if (!s) { errno = EBUSY; return -1; }
        static int registered;
        if (!registered && !atexit(cp_network_abandon)) registered = 1;
        int h = backend->open(backend->ctx, j->target);
        if (h < 0) return -1;
        memset(s, 0, sizeof(*s));
        s->used = 1; s->handle = h; s->id = j->id; s->copy = j->copy;
        memcpy(s->token, j->token, sizeof(s->token));
        strcpy(s->queue, j->queue); strcpy(s->target, j->target);
    }
    if (offset > s->sent) { drop(s, 0); return CP_NETWORK_RESTART; }
    size_t skip = s->sent - offset;
    if (skip >= n) return (int)n;              /* acknowledged before */
    errno = 0;
    int w = backend->write(backend->ctx, s->handle, (const unsigned char *)data + skip, n - skip);
    if (w == CP_NET_PENDING) return CP_NETWORK_PENDING;      /* the backend's thread is still on it: nothing was accepted, nothing is lost */
    if (w < 0 || (size_t)w > n - skip) {
        int e = w < 0 && errno ? errno : EIO;
        drop(s, e); errno = e; return -1;
    }
    s->sent += (uint32_t)w;
    return w ? (int)(skip + (size_t)w) : 0;
}

int cp_network_finish(const struct cp_network_job *j)
{
    if (!usable(j)) return -1;
    struct remote *s = find(j);
    if (!s) {
        if (delivered(j) || !j->bytes) return 0;
        return CP_NETWORK_RESTART;
    }
    if (s->sent != j->bytes) { drop(s, 0); return CP_NETWORK_RESTART; }
    errno = 0;
    int e = backend->close(backend->ctx, s->handle);
    if (e == CP_NET_PENDING) return CP_NETWORK_PENDING;      /* the close runs on the backend's thread: the same call asks again */
    int saved = errno ? errno : EIO;
    memset(s, 0, sizeof(*s)); s->handle = -1;
    /* A failed close may or may not have queued the file; the copy is
     * resent from byte 0 (at-least-once, as a redirector retry would). */
    if (e) { errno = saved; return -1; }
    mark_delivered(j);
    return 0;
}

int cp_network_cancel(const struct cp_network_job *j)
{
    if (!usable(j)) return -1;
    int found = 0;
    for (unsigned i = 0; i < NETPRINT_SLOTS; i++) if (same_job(&slots[i], j)) { drop(&slots[i], 0); found = 1; }
    if (!found) { errno = ENOENT; return -1; }
    return 0;
}
