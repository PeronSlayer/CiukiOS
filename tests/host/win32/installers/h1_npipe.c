/* fx-inst-ikernel: call 102 named pipes shared by every process of one H1
 * installer run. Test-only, never in an image.
 *
 * The H1 adapters are separate Linux processes (one per Win32 process); the
 * kernel's named-pipe namespace (src/kernel/proc/channel_npipe.inc, the ABI
 * in ciuki/abi.h struct ciuki_npipe_args) is one per session, so DCOM
 * (rpcss.exe, a LocalServer32 EXE and its client, Wine 10.0 ncalrpc over
 * \\.\pipe\lrpc\...) needs one namespace for all of them. This broker lives
 * in the native fixture services library (host_services.build_bridge) and
 * answers kind-6 requests of every session.
 *
 * Semantics are those of the threaded host model tests/host/win32/
 * npipe_gate.c (names, instances, byte and message modes, listen/connect/
 * disconnect/closing states, peek, info, set-state, cancel generations,
 * close/dup/fcntl), with two differences that the H1 transport requires:
 *
 * - The broker never blocks: where the model waits for a change it returns
 *   H1_NP_BLOCK, and the adapter (h1_game.c npipe_gate) retries with its
 *   ticket lock released, so the process's other Win32 threads run, exactly
 *   where a kernel thread would sleep. A call that may not wait (NOWAIT in
 *   the call or in the end's state) still gets -EAGAIN.
 * - Descriptors are per process: fd FD0..FD0+FDS-1 of a pid name broker
 *   ends (an end is shared by dup()), as the kernel's per-process tables do;
 *   h1np_exit closes what a process left open.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <ciuki/abi.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>

#define H1_NP_BLOCK (-1000)
#define NAMES 64
#define INSTANCES 256
#define ENDS 1024
#define PROCESSES 64
#define FD0 40     /* below W32_NATIVE_FD_MAX (128): kernel32 keeps one byte of state per descriptor */
#define FDS 88
#define RING CIUKI_NPIPE_RING_MAX
#define F_GETFD_ 1
#define F_SETFD_ 2
#define FD_CLOEXEC_ 1
enum { SYS_CLOSE = 35, SYS_DUP = 43, SYS_FCNTL = 45, SYS_NPIPE = 102 };

struct ring { uint8_t data[RING]; unsigned head, bytes; uint32_t msg[CIUKI_NPIPE_MESSAGES_MAX]; unsigned mh, mc; };
struct name { int used; char s[CIUKI_NPIPE_NAME_MAX]; unsigned length, count; uint32_t mode, max, timeout, out, in; };
struct inst { int used, name, refs, server_open, client_open; unsigned state; uint32_t mode, gen, end_mode[2], cancel[2]; struct ring ring[2]; };
struct end { int inst, side, refs; uint32_t gen, access; };
struct process { uint32_t pid; int used; int fds[FDS], cloexec[FDS]; };
static struct name names[NAMES];
static struct inst insts[INSTANCES];
static struct end ends[ENDS];
static struct process processes[PROCESSES];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t generations;
static unsigned live_ends;

static int find_name(const char *s, unsigned n)
{
    for (int i = 0; i < NAMES; i++) if (names[i].used && names[i].length == n && !memcmp(names[i].s, s, n)) return i;
    return -1;
}
static struct process *process_of(uint32_t pid, int create)
{
    for (int i = 0; i < PROCESSES; i++) if (processes[i].used && processes[i].pid == pid) return &processes[i];
    if (!create) return 0;
    for (int i = 0; i < PROCESSES; i++) if (!processes[i].used) {
        memset(&processes[i], 0, sizeof(processes[i]));
        processes[i].used = 1; processes[i].pid = pid;
        return &processes[i];
    }
    return 0;
}
static int new_fd(struct process *p, int end, int close_on_exec)
{
    for (int i = 0; i < FDS; i++) if (!p->fds[i]) { p->fds[i] = end + 1; p->cloexec[i] = close_on_exec; ends[end].refs++; return FD0 + i; }
    return -EMFILE;
}
static int new_end(int inst, int side, uint32_t access)
{
    for (int i = 0; i < ENDS; i++) if (!ends[i].refs) {
        ends[i] = (struct end){ inst, side, 0, insts[inst].gen, access }; insts[inst].refs++; live_ends++; return i;
    }
    return -1;
}
static struct end *end_of(struct process *p, int32_t fd)
{
    return p && fd >= FD0 && fd < FD0 + FDS && p->fds[fd - FD0] ? &ends[p->fds[fd - FD0] - 1] : 0;
}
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
    live_ends--;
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
}
static int listening(int name)
{
    for (int i = 0; i < INSTANCES; i++)   /* the oldest listening instance, as the kernel picks */
        if (insts[i].used && insts[i].name == name && insts[i].server_open && insts[i].state == CIUKI_NPIPE_LISTENING) return i;
    return -1;
}
static void fold(char *s, unsigned n) { for (unsigned i = 0; i < n; i++) if (s[i] >= 'a' && s[i] <= 'z') s[i] -= 32; }
static int nowait(struct end *e, uint32_t mode) { return (mode & CIUKI_NPIPE_NOWAIT) || (insts[e->inst].end_mode[e->side] & CIUKI_NPIPE_NOWAIT); }
static int cancelled(struct end *e, uint32_t cancel) { return cancel && insts[e->inst].cancel[e->side] != cancel; }

static int op_read(struct end *e, struct ciuki_npipe_args *a, uint8_t *data)
{
    struct inst *n = &insts[e->inst]; struct ring *r = &n->ring[e->side];
    if (!(n->mode & (e->side ? CIUKI_NPIPE_OUTBOUND : CIUKI_NPIPE_INBOUND)) || !(e->access & 1)) return -EBADF;
    int message = n->mode & CIUKI_NPIPE_MESSAGE;
    if (cancelled(e, a->cancel)) return -ECANCELED;
    unsigned st = state_of(e);
    if (st == CIUKI_NPIPE_LISTENING) return -EINPROGRESS;
    if (st == CIUKI_NPIPE_DISCONNECTED) return -ENOTCONN;
    int mread = n->end_mode[e->side] & CIUKI_NPIPE_READ_MESSAGE;
    if (message && r->mc && mread) {
        uint32_t left = r->msg[r->mh];
        unsigned take = a->bytes < left ? a->bytes : left;
        for (unsigned i = 0; i < take; i++) data[i] = r->data[(r->head + i) % RING];
        r->head = (r->head + take) % RING; r->bytes -= take; r->msg[r->mh] -= take;
        a->result = take; a->message = r->msg[r->mh];
        if (a->message) a->state |= CIUKI_NPIPE_MORE;
        else { r->mh = (r->mh + 1) % CIUKI_NPIPE_MESSAGES_MAX; r->mc--; }
        return 0;
    }
    if (r->bytes) {
        unsigned take = a->bytes < r->bytes ? a->bytes : r->bytes;
        for (unsigned i = 0; i < take; i++) data[i] = r->data[(r->head + i) % RING];
        r->head = (r->head + take) % RING; r->bytes -= take;
        for (unsigned left = take; message && r->mc && (left || !r->msg[r->mh]);) {
            unsigned part = r->msg[r->mh] < left ? r->msg[r->mh] : left;
            r->msg[r->mh] -= part; left -= part;
            if (r->msg[r->mh]) break;
            r->mh = (r->mh + 1) % CIUKI_NPIPE_MESSAGES_MAX; r->mc--;
        }
        a->result = take; return 0;
    }
    if (st == CIUKI_NPIPE_CLOSING) return -EPIPE;
    return nowait(e, a->mode) ? -EAGAIN : H1_NP_BLOCK;
}
static int op_write(struct end *e, struct ciuki_npipe_args *a, const uint8_t *data)
{
    struct inst *n = &insts[e->inst]; struct ring *r = &n->ring[e->side ^ 1];
    if (!(n->mode & (e->side ? CIUKI_NPIPE_INBOUND : CIUKI_NPIPE_OUTBOUND)) || !(e->access & 2)) return -EBADF;
    int message = n->mode & CIUKI_NPIPE_MESSAGE;
    if (a->bytes > RING) return -EINVAL;
    if (cancelled(e, a->cancel)) return -ECANCELED;
    unsigned st = state_of(e);
    if (st == CIUKI_NPIPE_LISTENING) return -EINPROGRESS;
    if (st == CIUKI_NPIPE_DISCONNECTED) return -ENOTCONN;
    if (st == CIUKI_NPIPE_CLOSING) return -EPIPE;
    if (RING - r->bytes >= a->bytes && r->mc < CIUKI_NPIPE_MESSAGES_MAX) {
        for (unsigned i = 0; i < a->bytes; i++) r->data[(r->head + r->bytes + i) % RING] = data[i];
        r->bytes += a->bytes;
        if (message) { r->msg[(r->mh + r->mc) % CIUKI_NPIPE_MESSAGES_MAX] = a->bytes; r->mc++; }
        a->result = a->bytes; return 0;
    }
    return nowait(e, a->mode) ? -EAGAIN : H1_NP_BLOCK;
}
static int op(struct process *p, struct ciuki_npipe_args *a, const uint8_t *name, uint8_t *data)
{
    struct end *e = 0;
    if (a->action != CIUKI_NPIPE_CREATE && a->action != CIUKI_NPIPE_OPEN && a->action != CIUKI_NPIPE_WAIT) {
        e = end_of(p, a->fd);
        if (!e) return -EBADF;
    }
    char s[CIUKI_NPIPE_NAME_MAX]; unsigned length = a->name_bytes;
    if (!e) {
        if (!length || !name) return -EINVAL;
        if (length > CIUKI_NPIPE_NAME_MAX) return -ENAMETOOLONG;
        memcpy(s, name, length); fold(s, length);
    }
    struct inst *n = e ? &insts[e->inst] : 0;
    switch (a->action) {
    case CIUKI_NPIPE_CREATE: {
        uint32_t shape = CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND | CIUKI_NPIPE_MESSAGE;
        if (!(a->mode & 3) || !a->instances || a->instances > 255 || ((a->mode & CIUKI_NPIPE_READ_MESSAGE) && !(a->mode & CIUKI_NPIPE_MESSAGE))) return -EINVAL;
        int k = find_name(s, length);
        if (k >= 0 && ((a->mode & CIUKI_NPIPE_FIRST) || (names[k].mode & 3) != (a->mode & 3))) return -EACCES;
        if (k >= 0 && names[k].count >= names[k].max) return -EBUSY;
        int i = 0; while (i < INSTANCES && insts[i].used) i++;
        if (i == INSTANCES) return -ENOMEM;
        int fresh = k < 0;
        if (fresh) {
            for (k = 0; k < NAMES && names[k].used; k++) {}
            if (k == NAMES) return -ENOMEM;
            names[k] = (struct name){ 1, {0}, length, 0, a->mode & shape, a->instances, a->timeout ? a->timeout : 50, a->out_quota, a->in_quota };
            memcpy(names[k].s, s, length);
        }
        insts[i] = (struct inst){ .used = 1, .name = k, .server_open = 1, .state = CIUKI_NPIPE_LISTENING, .mode = a->mode & shape,
            .end_mode = { a->mode & (CIUKI_NPIPE_READ_MESSAGE | CIUKI_NPIPE_NOWAIT), 0 }, .cancel = { 1, 1 } };
        names[k].count++;
        int en = new_end(i, 0, (a->mode & CIUKI_NPIPE_INBOUND ? 1 : 0) | (a->mode & CIUKI_NPIPE_OUTBOUND ? 2 : 0));
        int fd = en < 0 ? -ENOMEM : new_fd(p, en, (a->mode & CIUKI_NPIPE_CLOEXEC) != 0);
        if (fd < 0) {   /* undo: the instance never existed */
            if (en >= 0) { live_ends--; ends[en].refs = 0; }
            insts[i].used = 0;
            if (!--names[k].count) names[k].used = 0;
            return fd;
        }
        a->fd = fd;
        return 0;
    }
    case CIUKI_NPIPE_OPEN: {
        int k = find_name(s, length);
        if (k < 0) return -ENOENT;
        if (a->mode & ~CIUKI_NPIPE_CLOEXEC & ~names[k].mode) return -EACCES;
        int i = listening(k);
        if (i < 0) return -EBUSY;
        int en = new_end(i, 1, (a->mode & CIUKI_NPIPE_OUTBOUND ? 1 : 0) | (a->mode & CIUKI_NPIPE_INBOUND ? 2 : 0));
        if (en < 0) return -ENOMEM;
        int fd = new_fd(p, en, (a->mode & CIUKI_NPIPE_CLOEXEC) != 0);
        if (fd < 0) { live_ends--; ends[en].refs = 0; insts[i].refs--; return fd; }
        insts[i].gen = ++generations; insts[i].state = CIUKI_NPIPE_CONNECTED; insts[i].client_open = 1;
        insts[i].end_mode[1] = 0;
        memset(&insts[i].ring, 0, sizeof(insts[i].ring));
        ends[en].gen = insts[i].gen;
        a->fd = fd;
        return 0;
    }
    case CIUKI_NPIPE_WAIT: {
        int k = find_name(s, length);
        if (k < 0 || !names[k].count) return -ENOENT;
        if (listening(k) >= 0) return 0;
        /* The adapter's deadline: the call's timeout, or the name's default. */
        a->available = a->timeout ? a->timeout : names[k].timeout;
        return H1_NP_BLOCK;
    }
    case CIUKI_NPIPE_LISTEN:
        if (e->side) return -ENOTTY;
        if (cancelled(e, a->cancel)) return -ECANCELED;
        if (n->state == CIUKI_NPIPE_CONNECTED) return -EISCONN;
        if (n->state == CIUKI_NPIPE_CLOSING) return -EPIPE;
        if (n->state == CIUKI_NPIPE_DISCONNECTED) {
            n->state = CIUKI_NPIPE_LISTENING;
            if (nowait(e, a->mode)) return a->mode & CIUKI_NPIPE_NOWAIT ? -EAGAIN : 0;
            return H1_NP_BLOCK;
        }
        return nowait(e, a->mode) ? -EAGAIN : H1_NP_BLOCK;
    case CIUKI_NPIPE_DISCONNECT:
        if (e->side) return -ENOTTY;
        if (n->state == CIUKI_NPIPE_LISTENING) return -EINPROGRESS;
        if (n->state == CIUKI_NPIPE_DISCONNECTED) return -ENOTCONN;
        memset(&n->ring, 0, sizeof(n->ring));
        n->state = CIUKI_NPIPE_DISCONNECTED; n->client_open = 0; n->gen = ++generations; n->cancel[1]++;
        return 0;
    case CIUKI_NPIPE_PEEK: {
        unsigned st = state_of(e); struct ring *r = &n->ring[e->side];
        if (st == CIUKI_NPIPE_LISTENING) return -EINPROGRESS;
        if (st == CIUKI_NPIPE_DISCONNECTED) return -ENOTCONN;
        if (st == CIUKI_NPIPE_CLOSING && !r->bytes && !r->mc) return -EPIPE;
        uint32_t head = (n->mode & CIUKI_NPIPE_MESSAGE) && r->mc ? r->msg[r->mh] : r->bytes;
        unsigned take = a->bytes < head ? a->bytes : head;
        for (unsigned i = 0; i < take; i++) data[i] = r->data[(r->head + i) % RING];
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
    case CIUKI_NPIPE_READ: return op_read(e, a, data);
    case CIUKI_NPIPE_WRITE: return op_write(e, a, data);
    case CIUKI_NPIPE_CANCEL:
        a->cancel = ++n->cancel[e->side]; return 0;
    default: return -EINVAL;
    }
}

/* One gate call of process `pid`: call 102 with `args` (the 72-byte record,
 * pointers ignored), `name` its name bytes, `data` the WRITE input or the
 * READ/PEEK output (args->bytes long); or close/dup/fcntl(ecx, edx) of fd
 * args->fd. Returns the call's result, or H1_NP_BLOCK: retry later. */
int32_t h1np_call(uint32_t pid, uint32_t nr, struct ciuki_npipe_args *a, const uint8_t *name, uint8_t *data,
                  uint32_t ecx, uint32_t edx)
{
    pthread_mutex_lock(&lock);
    int32_t r;
    struct process *p = process_of(pid, nr == SYS_NPIPE && (a->action == CIUKI_NPIPE_CREATE || a->action == CIUKI_NPIPE_OPEN));
    if (nr == SYS_NPIPE) {
        if (a->version != CIUKI_NPIPE_VERSION || a->size != sizeof(*a)) r = -EINVAL;
        else if (!p && (a->action == CIUKI_NPIPE_CREATE || a->action == CIUKI_NPIPE_OPEN)) r = -EMFILE;
        else {
            struct end *e = a->action > CIUKI_NPIPE_WAIT || a->action == CIUKI_NPIPE_LISTEN || a->action == CIUKI_NPIPE_DISCONNECT ? end_of(p, a->fd) : 0;
            uint32_t generation = e ? insts[e->inst].cancel[e->side] : 0, in = a->cancel;
            a->result = a->available = a->message = a->state = 0;
            r = op(p, a, name, data);
            if (e && a->action != CIUKI_NPIPE_CANCEL && a->action != CIUKI_NPIPE_INFO) a->cancel = in ? in : generation;
        }
    } else {
        int32_t fd = a->fd;
        struct end *e = end_of(p, fd);
        if (!e) r = -EBADF;
        else if (nr == SYS_CLOSE) { p->fds[fd - FD0] = 0; release_end(e); r = 0; }
        else if (nr == SYS_DUP) r = new_fd(p, (int)(e - ends), 0);
        else if (nr == SYS_FCNTL && ecx == F_GETFD_) r = p->cloexec[fd - FD0] ? FD_CLOEXEC_ : 0;
        else if (nr == SYS_FCNTL && ecx == F_SETFD_) { p->cloexec[fd - FD0] = (edx & FD_CLOEXEC_) != 0; r = 0; }
        else r = -EINVAL;
    }
    pthread_mutex_unlock(&lock);
    return r;
}

/* A process ended: its descriptors close, as the kernel's do at exit. */
void h1np_exit(uint32_t pid)
{
    pthread_mutex_lock(&lock);
    struct process *p = process_of(pid, 0);
    for (int i = 0; p && i < FDS; i++)
        if (p->fds[i]) { struct end *e = &ends[p->fds[i] - 1]; p->fds[i] = 0; release_end(e); }
    if (p) p->used = 0;
    pthread_mutex_unlock(&lock);
}

/* Diagnostics for the host tests: live ends and named pipes. */
unsigned h1np_live(void)
{
    pthread_mutex_lock(&lock);
    unsigned n = live_ends;
    pthread_mutex_unlock(&lock);
    return n;
}
