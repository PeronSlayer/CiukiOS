/* Host side of call 102 for kernel32_npipe_test.c: a threaded model of the
 * kernel contract in ciuki/abi.h (struct ciuki_npipe_args). The production
 * kernel code itself is tested by tests/host/proc/npipe_test.c; this model
 * lets the production kernel32 layer run with real blocking threads.
 * Descriptors 100-127 are model pipe ends. Built with -m32 (i686 pointers).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <ciuki/abi.h>
#include <pthread.h>
#include <string.h>
#include <time.h>
#define NAMES 8
#define INSTANCES 32
#define RING 65536u
#define FD0 100
#define FDS 28
struct ring { uint8_t data[RING]; unsigned head, bytes; uint32_t msg[CIUKI_NPIPE_MESSAGES_MAX]; unsigned mh, mc; };
struct name { int used; char s[CIUKI_NPIPE_NAME_MAX]; unsigned length, count; uint32_t mode, max, timeout, out, in; };
struct inst { int used, name, refs, server_open, client_open; unsigned state; uint32_t mode, gen, end_mode[2], cancel[2]; struct ring ring[2]; };
struct end { int inst, side, refs; uint32_t gen, access; };
static struct name names[NAMES];
static struct inst insts[INSTANCES];
static struct end ends[FDS];
static int fds[FDS], cloexec[FDS];   /* fd slot -> end index + 1 */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static uint32_t generations;
unsigned npg_calls, npg_live_ends;

static int find_name(const char *s, unsigned n)
{
    for (int i = 0; i < NAMES; i++) if (names[i].used && names[i].length == n && !memcmp(names[i].s, s, n)) return i;
    return -1;
}
static int new_fd(int end, int close_on_exec)
{
    for (int i = 0; i < FDS; i++) if (!fds[i]) { fds[i] = end + 1; cloexec[i] = close_on_exec; ends[end].refs++; return FD0 + i; }
    return -EMFILE;
}
static int new_end(int inst, int side, uint32_t access)
{
    for (int i = 0; i < FDS; i++) if (!ends[i].refs) {
        ends[i] = (struct end){ inst, side, 0, insts[inst].gen, access }; insts[inst].refs++; npg_live_ends++; return i;
    }
    return -1;
}
static struct end *end_of(int32_t fd) { return fd >= FD0 && fd < FD0 + FDS && fds[fd - FD0] ? &ends[fds[fd - FD0] - 1] : 0; }
static unsigned state_of(struct end *e)
{
    struct inst *n = &insts[e->inst];
    if (!e->side) return n->state;
    if (e->gen != n->gen) return CIUKI_NPIPE_DISCONNECTED;
    if (!n->server_open) return CIUKI_NPIPE_CLOSING;
    return n->state;
}
static void release_end(struct end *e)
{
    struct inst *n = &insts[e->inst];
    if (--e->refs) return;
    npg_live_ends--;
    if (!e->side) {
        n->server_open = 0;
        if (n->name >= 0 && !--names[n->name].count) names[n->name].used = 0;
        n->name = -1;
        if (n->state == CIUKI_NPIPE_CONNECTED) n->state = CIUKI_NPIPE_CLOSING;
    } else if (e->gen == n->gen && n->client_open) {
        n->client_open = 0;
        if (n->state == CIUKI_NPIPE_CONNECTED) n->state = CIUKI_NPIPE_CLOSING;
    }
    if (!--n->refs) n->used = 0;
    pthread_cond_broadcast(&changed);
}
static int listening(int name)
{
    for (int i = 0; i < INSTANCES; i++)   /* the oldest listening instance, as the kernel picks */
        if (insts[i].used && insts[i].name == name && insts[i].server_open && insts[i].state == CIUKI_NPIPE_LISTENING) return i;
    return -1;
}
static void fold(char *s, unsigned n) { for (unsigned i = 0; i < n; i++) if (s[i] >= 'a' && s[i] <= 'z') s[i] -= 32; }
static int nowait(struct end *e, uint32_t mode) { return (mode & CIUKI_NPIPE_NOWAIT) || (insts[e->inst].end_mode[e->side] & CIUKI_NPIPE_NOWAIT); }
static void wait_change(void) { pthread_cond_wait(&changed, &lock); }
static int cancelled(struct end *e, uint32_t cancel) { return cancel && insts[e->inst].cancel[e->side] != cancel; }

static int op_read(struct end *e, struct ciuki_npipe_args *a)
{
    struct inst *n = &insts[e->inst]; struct ring *r = &n->ring[e->side];
    if (!(n->mode & (e->side ? CIUKI_NPIPE_OUTBOUND : CIUKI_NPIPE_INBOUND)) || !(e->access & 1)) return -EBADF;
    int message = n->mode & CIUKI_NPIPE_MESSAGE;
    for (;;) {
        if (cancelled(e, a->cancel)) return -ECANCELED;
        unsigned st = state_of(e);
        if (st == CIUKI_NPIPE_LISTENING) return -EINPROGRESS;
        if (st == CIUKI_NPIPE_DISCONNECTED) return -ENOTCONN;
        int mread = n->end_mode[e->side] & CIUKI_NPIPE_READ_MESSAGE;
        if (message && r->mc) {
            uint32_t left = r->msg[r->mh];
            if (mread) {
                unsigned take = a->bytes < left ? a->bytes : left;
                for (unsigned i = 0; i < take; i++) ((uint8_t *)(uintptr_t)a->buffer)[i] = r->data[(r->head + i) % RING];
                r->head = (r->head + take) % RING; r->bytes -= take; r->msg[r->mh] -= take;
                a->result = take; a->message = r->msg[r->mh];
                if (a->message) a->state |= CIUKI_NPIPE_MORE;
                else { r->mh = (r->mh + 1) % CIUKI_NPIPE_MESSAGES_MAX; r->mc--; }
                pthread_cond_broadcast(&changed); return 0;
            }
        }
        if (r->bytes) {
            unsigned take = a->bytes < r->bytes ? a->bytes : r->bytes;
            for (unsigned i = 0; i < take; i++) ((uint8_t *)(uintptr_t)a->buffer)[i] = r->data[(r->head + i) % RING];
            r->head = (r->head + take) % RING; r->bytes -= take;
            for (unsigned left = take; message && r->mc && (left || !r->msg[r->mh]);) {
                unsigned part = r->msg[r->mh] < left ? r->msg[r->mh] : left;
                r->msg[r->mh] -= part; left -= part;
                if (r->msg[r->mh]) break;
                r->mh = (r->mh + 1) % CIUKI_NPIPE_MESSAGES_MAX; r->mc--;
            }
            a->result = take; pthread_cond_broadcast(&changed); return 0;
        }
        if (st == CIUKI_NPIPE_CLOSING) return -EPIPE;
        if (nowait(e, a->mode)) return -EAGAIN;
        wait_change();
    }
}
static int op_write(struct end *e, struct ciuki_npipe_args *a)
{
    struct inst *n = &insts[e->inst]; struct ring *r = &n->ring[e->side ^ 1];
    if (!(n->mode & (e->side ? CIUKI_NPIPE_INBOUND : CIUKI_NPIPE_OUTBOUND)) || !(e->access & 2)) return -EBADF;
    int message = n->mode & CIUKI_NPIPE_MESSAGE;
    if (a->bytes > RING) return -EINVAL;
    for (;;) {
        if (cancelled(e, a->cancel)) return -ECANCELED;
        unsigned st = state_of(e);
        if (st == CIUKI_NPIPE_LISTENING) return -EINPROGRESS;
        if (st == CIUKI_NPIPE_DISCONNECTED) return -ENOTCONN;
        if (st == CIUKI_NPIPE_CLOSING) return -EPIPE;
        if (RING - r->bytes >= a->bytes && r->mc < CIUKI_NPIPE_MESSAGES_MAX) {
            for (unsigned i = 0; i < a->bytes; i++) r->data[(r->head + r->bytes + i) % RING] = ((const uint8_t *)(uintptr_t)a->buffer)[i];
            r->bytes += a->bytes;
            if (message) { r->msg[(r->mh + r->mc) % CIUKI_NPIPE_MESSAGES_MAX] = a->bytes; r->mc++; }
            a->result = a->bytes; pthread_cond_broadcast(&changed); return 0;
        }
        if (nowait(e, a->mode)) return -EAGAIN;
        wait_change();
    }
}
static int op(struct ciuki_npipe_args *a)
{
    struct end *e = 0;
    if (a->action != CIUKI_NPIPE_CREATE && a->action != CIUKI_NPIPE_OPEN && a->action != CIUKI_NPIPE_WAIT) {
        e = end_of(a->fd);
        if (!e) return a->fd >= 0 && a->fd < 3 ? -EBADF : -EBADF;
    }
    char s[CIUKI_NPIPE_NAME_MAX]; unsigned length = a->name_bytes;
    if (!e) {
        if (!length) return -EINVAL;
        if (length > CIUKI_NPIPE_NAME_MAX) return -ENAMETOOLONG;
        memcpy(s, (const void *)(uintptr_t)a->name, length); fold(s, length);
    }
    struct inst *n = e ? &insts[e->inst] : 0;
    switch (a->action) {
    case CIUKI_NPIPE_CREATE: {
        uint32_t shape = CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND | CIUKI_NPIPE_MESSAGE;
        if (!(a->mode & 3) || !a->instances || a->instances > 255 || ((a->mode & CIUKI_NPIPE_READ_MESSAGE) && !(a->mode & CIUKI_NPIPE_MESSAGE))) return -EINVAL;
        int k = find_name(s, length);
        if (k >= 0 && ((a->mode & CIUKI_NPIPE_FIRST) || (names[k].mode & 3) != (a->mode & 3))) return -EACCES;
        if (k >= 0 && names[k].count >= names[k].max) return -EBUSY;
        if (k < 0) {
            for (k = 0; k < NAMES && names[k].used; k++) {}
            if (k == NAMES) return -ENOMEM;
            names[k] = (struct name){ 1, {0}, length, 0, a->mode & shape, a->instances, a->timeout ? a->timeout : 50, a->out_quota, a->in_quota };
            memcpy(names[k].s, s, length);
        }
        int i = 0; while (i < INSTANCES && insts[i].used) i++;
        if (i == INSTANCES) return -ENOMEM;
        insts[i] = (struct inst){ .used = 1, .name = k, .server_open = 1, .state = CIUKI_NPIPE_LISTENING, .mode = a->mode & shape,
            .end_mode = { a->mode & (CIUKI_NPIPE_READ_MESSAGE | CIUKI_NPIPE_NOWAIT), 0 }, .cancel = { 1, 1 } };
        names[k].count++;
        int en = new_end(i, 0, (a->mode & CIUKI_NPIPE_INBOUND ? 1 : 0) | (a->mode & CIUKI_NPIPE_OUTBOUND ? 2 : 0));
        a->fd = new_fd(en, (a->mode & CIUKI_NPIPE_CLOEXEC) != 0);
        pthread_cond_broadcast(&changed);
        return 0;
    }
    case CIUKI_NPIPE_OPEN: {
        int k = find_name(s, length);
        if (k < 0) return -ENOENT;
        if (a->mode & ~CIUKI_NPIPE_CLOEXEC & ~names[k].mode) return -EACCES;
        int i = listening(k);
        if (i < 0) return -EBUSY;
        insts[i].gen = ++generations; insts[i].state = CIUKI_NPIPE_CONNECTED; insts[i].client_open = 1;
        insts[i].end_mode[1] = 0;
        memset(&insts[i].ring, 0, sizeof(insts[i].ring));
        int en = new_end(i, 1, (a->mode & CIUKI_NPIPE_OUTBOUND ? 1 : 0) | (a->mode & CIUKI_NPIPE_INBOUND ? 2 : 0));
        a->fd = new_fd(en, (a->mode & CIUKI_NPIPE_CLOEXEC) != 0);
        pthread_cond_broadcast(&changed);
        return 0;
    }
    case CIUKI_NPIPE_WAIT: {
        int k = find_name(s, length);
        if (k < 0) return -ENOENT;
        uint32_t ms = a->timeout ? a->timeout : names[k].timeout;
        struct timespec until; clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += ms / 1000; until.tv_nsec += (long)(ms % 1000) * 1000000L;
        if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
        for (;;) {
            if (!names[k].used || !names[k].count) return -ENOENT;
            if (listening(k) >= 0) return 0;
            if (ms == UINT32_MAX) wait_change();
            else if (pthread_cond_timedwait(&changed, &lock, &until)) return listening(k) >= 0 ? 0 : -ETIMEDOUT;
        }
    }
    case CIUKI_NPIPE_LISTEN:
        if (e->side) return -ENOTTY;
        if (n->state == CIUKI_NPIPE_CONNECTED) return -EISCONN;
        if (n->state == CIUKI_NPIPE_CLOSING) return -EPIPE;
        if (n->state == CIUKI_NPIPE_DISCONNECTED) {
            n->state = CIUKI_NPIPE_LISTENING; pthread_cond_broadcast(&changed);
            if (nowait(e, a->mode)) return a->mode & CIUKI_NPIPE_NOWAIT ? -EAGAIN : 0;
        } else if (nowait(e, a->mode)) return -EAGAIN;
        for (;;) {
            if (cancelled(e, a->cancel)) return -ECANCELED;
            if (n->state == CIUKI_NPIPE_CONNECTED || n->state == CIUKI_NPIPE_CLOSING) return 0;
            if (n->state != CIUKI_NPIPE_LISTENING) return -ENOTCONN;
            wait_change();
        }
    case CIUKI_NPIPE_DISCONNECT:
        if (e->side) return -ENOTTY;
        if (n->state == CIUKI_NPIPE_LISTENING) return -EINPROGRESS;
        if (n->state == CIUKI_NPIPE_DISCONNECTED) return -ENOTCONN;
        memset(&n->ring, 0, sizeof(n->ring));
        n->state = CIUKI_NPIPE_DISCONNECTED; n->client_open = 0; n->gen = ++generations; n->cancel[1]++;
        pthread_cond_broadcast(&changed);
        return 0;
    case CIUKI_NPIPE_PEEK: {
        unsigned st = state_of(e); struct ring *r = &n->ring[e->side];
        if (st == CIUKI_NPIPE_LISTENING) return -EINPROGRESS;
        if (st == CIUKI_NPIPE_DISCONNECTED) return -ENOTCONN;
        if (st == CIUKI_NPIPE_CLOSING && !r->bytes && !r->mc) return -EPIPE;
        uint32_t head = (n->mode & CIUKI_NPIPE_MESSAGE) && r->mc ? r->msg[r->mh] : r->bytes;
        unsigned take = a->bytes < head ? a->bytes : head;
        for (unsigned i = 0; i < take; i++) ((uint8_t *)(uintptr_t)a->buffer)[i] = r->data[(r->head + i) % RING];
        a->result = take; a->available = r->bytes;
        a->message = (n->mode & CIUKI_NPIPE_MESSAGE) && r->mc ? r->msg[r->mh] - take : 0;
        return 0;
    }
    case CIUKI_NPIPE_INFO:
        a->mode = n->mode | n->end_mode[e->side] | (e->side ? 0 : CIUKI_NPIPE_SERVER);
        a->instances = n->name >= 0 ? names[n->name].max : 0; a->result = n->name >= 0 ? names[n->name].count : 0;
        a->out_quota = n->name >= 0 ? names[n->name].out : 0; a->in_quota = n->name >= 0 ? names[n->name].in : 0;
        a->timeout = n->name >= 0 ? names[n->name].timeout : 0;
        a->state = state_of(e); a->cancel = n->cancel[e->side];
        a->available = n->ring[e->side].bytes; a->message = n->ring[e->side ^ 1].bytes;
        return 0;
    case CIUKI_NPIPE_SET_STATE:
        if (a->mode & ~(CIUKI_NPIPE_READ_MESSAGE | CIUKI_NPIPE_NOWAIT)) return -EINVAL;
        if ((a->mode & CIUKI_NPIPE_READ_MESSAGE) && !(n->mode & CIUKI_NPIPE_MESSAGE)) return -EINVAL;
        if (e->side && e->gen != n->gen) return -ENOTCONN;
        n->end_mode[e->side] = a->mode;
        return 0;
    case CIUKI_NPIPE_READ: return op_read(e, a);
    case CIUKI_NPIPE_WRITE: return op_write(e, a);
    case CIUKI_NPIPE_CANCEL:
        a->cancel = ++n->cancel[e->side]; pthread_cond_broadcast(&changed); return 0;
    default: return -EINVAL;
    }
}
enum { SYS_CLOSE = 35, SYS_DUP = 43, SYS_FCNTL = 45, SYS_NPIPE = 102 };
int32_t k32_native_host_gate(uint32_t nr, uintptr_t ebx, uintptr_t ecx, uint32_t edx)
{
    pthread_mutex_lock(&lock); npg_calls++;
    int32_t r;
    if (nr == SYS_NPIPE) {
        struct ciuki_npipe_args *a = (struct ciuki_npipe_args *)ebx;
        if (a->version != CIUKI_NPIPE_VERSION || a->size != sizeof(*a)) r = -EINVAL;
        else {
            struct end *e = a->action > CIUKI_NPIPE_WAIT || a->action == CIUKI_NPIPE_LISTEN || a->action == CIUKI_NPIPE_DISCONNECT ? end_of(a->fd) : 0;
            uint32_t generation = e ? insts[e->inst].cancel[e->side] : 0, in = a->cancel;
            a->result = a->available = a->message = a->state = 0;
            if (e) e->refs++;              /* a blocked call keeps its end, as the kernel's operation does */
            r = op(a);
            if (e && a->action != CIUKI_NPIPE_CANCEL && a->action != CIUKI_NPIPE_INFO) a->cancel = in ? in : generation;
            if (e) release_end(e);
        }
    } else {
        struct end *e = end_of((int32_t)ebx);
        if (!e) r = -EBADF;
        else if (nr == SYS_CLOSE) { fds[ebx - FD0] = 0; release_end(e); r = 0; }
        else if (nr == SYS_DUP) r = new_fd((int)(e - ends), 0);
        else if (nr == SYS_FCNTL && ecx == F_GETFD) r = cloexec[ebx - FD0] ? FD_CLOEXEC : 0;
        else if (nr == SYS_FCNTL && ecx == F_SETFD) { cloexec[ebx - FD0] = (edx & FD_CLOEXEC) != 0; r = 0; }
        else r = -EINVAL;
    }
    pthread_mutex_unlock(&lock);
    return r;
}
int npg_cloexec(int32_t fd) { return fd >= FD0 && fd < FD0 + FDS ? cloexec[fd - FD0] : -1; }
unsigned npg_open_fds(void) { unsigned n = 0; for (int i = 0; i < FDS; i++) n += fds[i] != 0; return n; }
