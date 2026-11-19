/* Host side of call 105 for kernel32_mailslot_test.c: a threaded model of the
 * kernel contract in ciuki/abi.h (struct ciuki_mailslot_args). The production
 * kernel code itself is tested by tests/host/proc/mailslot_test.c; this model
 * lets the production kernel32 layer (mailslot.c, files.c) run with real
 * blocking threads. Descriptors 100-115 are model mailslot ends. -m32.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <ciuki/abi.h>
#include <pthread.h>
#include <string.h>
#include <time.h>
#define SLOTS 4
#define QUEUE 16
#define FD0 100
#define FDS 16
struct message { uint32_t bytes; uint8_t data[1024]; };
struct slot { int used, server_open, refs; char name[CIUKI_MAILSLOT_NAME_MAX]; unsigned length, head, count;
              uint32_t max, timeout, cancel; struct message queue[QUEUE]; };
struct end { int slot, side, refs; };
static struct slot slots[SLOTS];
static struct end ends[FDS];
static int fds[FDS], cloexec[FDS];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
unsigned msg_live_ends, msg_calls;

static int new_fd(int end, int close_on_exec)
{
    for (int i = 0; i < FDS; i++) if (!fds[i]) { fds[i] = end + 1; cloexec[i] = close_on_exec; ends[end].refs++; return FD0 + i; }
    return -EMFILE;
}
static int new_end(int slot, int side)
{
    for (int i = 0; i < FDS; i++) if (!ends[i].refs) { ends[i] = (struct end){ slot, side, 0 }; slots[slot].refs++; msg_live_ends++; return i; }
    return -1;
}
static struct end *end_of(int32_t fd) { return fd >= FD0 && fd < FD0 + FDS && fds[fd - FD0] ? &ends[fds[fd - FD0] - 1] : 0; }
static void release_end(struct end *e)
{
    struct slot *s = &slots[e->slot];
    if (--e->refs) return;
    msg_live_ends--;
    if (!e->side) { s->server_open = 0; s->used = 0; s->count = 0; pthread_cond_broadcast(&changed); }
    if (!--s->refs) memset(s, 0, sizeof(*s));
}
static int op(struct ciuki_mailslot_args *a)
{
    struct end *e = a->action > CIUKI_MAILSLOT_OPEN ? end_of(a->fd) : 0;
    char name[CIUKI_MAILSLOT_NAME_MAX];
    if (a->action > CIUKI_MAILSLOT_OPEN && !e) return -EBADF;
    switch (a->action) {
    case CIUKI_MAILSLOT_CREATE:
    case CIUKI_MAILSLOT_OPEN: {
        if (!a->name_bytes || a->name_bytes > sizeof(name)) return -EINVAL;
        memcpy(name, (void *)(uintptr_t)a->name, a->name_bytes);
        for (unsigned i = 0; i < a->name_bytes; i++) if (name[i] >= 'A' && name[i] <= 'Z') name[i] = (char)(name[i] + 32);
        int found = -1, free_slot = -1;
        for (int i = 0; i < SLOTS; i++) {
            if (slots[i].used && slots[i].length == a->name_bytes && !memcmp(slots[i].name, name, a->name_bytes)) found = i;
            if (!slots[i].used && !slots[i].refs && free_slot < 0) free_slot = i;
        }
        if (a->action == CIUKI_MAILSLOT_OPEN) {
            if (found < 0) return -ENOENT;
            int end = new_end(found, 1); if (end < 0) return -ENFILE;
            int fd = new_fd(end, a->mode & CIUKI_MAILSLOT_CLOEXEC); if (fd < 0) return fd;
            a->fd = fd; return 0;
        }
        if (found >= 0) return -EEXIST;
        if (free_slot < 0) return -ENOSPC;
        struct slot *s = &slots[free_slot];
        memcpy(s->name, name, a->name_bytes); s->length = a->name_bytes; s->used = s->server_open = 1;
        s->max = a->max_message; s->timeout = a->timeout;
        int end = new_end(free_slot, 0); int fd = new_fd(end, a->mode & CIUKI_MAILSLOT_CLOEXEC);
        a->fd = fd; return 0;
    }
    case CIUKI_MAILSLOT_INFO: {
        struct slot *s = &slots[e->slot];
        if (e->side) return -EINVAL;
        a->max_message = s->max; a->timeout = s->timeout; a->count = s->count;
        a->next_size = s->count ? s->queue[s->head].bytes : CIUKI_MAILSLOT_NO_MESSAGE; a->cancel = s->cancel;
        return 0;
    }
    case CIUKI_MAILSLOT_SET_TIMEOUT:
        if (e->side) return -EINVAL;
        slots[e->slot].timeout = a->timeout; return 0;
    case CIUKI_MAILSLOT_CANCEL:
        if (e->side) return -EINVAL;
        a->cancel = ++slots[e->slot].cancel; pthread_cond_broadcast(&changed); return 0;
    case CIUKI_MAILSLOT_WRITE: {
        struct slot *s = &slots[e->slot];
        if (!e->side) return -EINVAL;
        if (a->bytes > sizeof(s->queue[0].data) || (s->max && a->bytes > s->max)) return -EINVAL;
        if (!s->server_open) return -ENOENT;
        if (s->count >= QUEUE) return -ENOSPC;
        struct message *m = &s->queue[(s->head + s->count++) % QUEUE];
        m->bytes = a->bytes; memcpy(m->data, (void *)(uintptr_t)a->buffer, a->bytes);
        a->result = a->bytes; pthread_cond_broadcast(&changed); return 0;
    }
    case CIUKI_MAILSLOT_READ: {
        struct slot *s = &slots[e->slot];
        if (e->side) return -EINVAL;
        uint32_t generation = s->cancel, timeout = s->timeout;
        struct timespec until; clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += timeout / 1000; until.tv_nsec += (long)(timeout % 1000) * 1000000L;
        if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
        for (;;) {
            if (s->cancel != generation) return -ECANCELED;
            if (s->count) {
                struct message *m = &s->queue[s->head];
                if (m->bytes > a->bytes) { a->next_size = m->bytes; return -EMSGSIZE; }
                memcpy((void *)(uintptr_t)a->buffer, m->data, m->bytes); a->result = m->bytes;
                s->head = (s->head + 1) % QUEUE; s->count--; return 0;
            }
            if (!s->server_open) return -EPIPE;
            if (a->mode & CIUKI_MAILSLOT_NOWAIT) return -EAGAIN;
            if (!timeout) return -ETIMEDOUT;
            if (timeout == CIUKI_MAILSLOT_WAIT_FOREVER) pthread_cond_wait(&changed, &lock);
            else if (pthread_cond_timedwait(&changed, &lock, &until)) return -ETIMEDOUT;
        }
    }
    default: return -EINVAL;
    }
}
enum { SYS_CLOSE = 35, SYS_DUP = 43, SYS_FCNTL = 45, SYS_MAILSLOT = 105 };
int32_t k32_native_host_gate(uint32_t nr, uintptr_t ebx, uintptr_t ecx, uint32_t edx)
{
    pthread_mutex_lock(&lock); msg_calls++;
    int32_t r;
    if (nr == SYS_MAILSLOT) {
        struct ciuki_mailslot_args *a = (struct ciuki_mailslot_args *)ebx;
        if (a->version != CIUKI_MAILSLOT_VERSION || a->size != sizeof(*a)) r = -EINVAL;
        else {
            struct end *e = a->action > CIUKI_MAILSLOT_OPEN ? end_of(a->fd) : 0;
            a->result = a->next_size = a->count = 0;
            if (e) e->refs++;              /* a blocked call keeps its end */
            r = op(a);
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
int msg_cloexec(int32_t fd) { return fd >= FD0 && fd < FD0 + FDS ? cloexec[fd - FD0] : -1; }
