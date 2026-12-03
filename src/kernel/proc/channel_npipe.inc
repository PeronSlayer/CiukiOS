/* fx-bc-ax8 round 4: Win32 named pipes (\\.\pipe\NAME) over channel pipes.
 * Included by channel.c (struct channel, channel_wake, operations).
 *
 * Semantics follow the NT named pipe file system as Wine 10.0 models it
 * (server/named_pipe.c) and the Microsoft CreateNamedPipe, ConnectNamedPipe,
 * DisconnectNamedPipe, WaitNamedPipe, PeekNamedPipe and named pipe
 * read/write documentation (docs/validation/fx-bc-ax8.md section 8):
 * - a name lives while it has server instances; every instance is one
 *   channel whose side 0 is the server end and side 1 the current client;
 * - a new instance listens at once; a client takes the first listening
 *   instance; DisconnectNamedPipe discards buffered data, detaches the
 *   client (its later calls fail as not connected) and leaves the instance
 *   disconnected until the next listen;
 * - closing one end leaves the other's buffered data readable, then reads
 *   report a broken pipe and writes a closing pipe;
 * - message-type pipes keep message boundaries in each direction; a reader
 *   in message mode gets at most one message per read and is told when the
 *   message continues; byte mode reads across messages.
 * Data rings are page arrays sized from the quotas (4 KiB to 64 KiB); a
 * message larger than its ring streams through it. */
#define NPIPE_RING_PAGES (CIUKI_NPIPE_RING_MAX / 4096u)
struct npipe_ring {
    uint32_t pages[NPIPE_RING_PAGES];
    unsigned npages, head, bytes;
    uint32_t msg[CIUKI_NPIPE_MESSAGES_MAX]; /* remaining bytes of each queued message */
    unsigned msg_head, msg_count;
    uint32_t msg_open; /* bytes the tail message still expects from its writer */
    bool writing;      /* a writer is streaming the tail message */
};
struct npipe_name {
    struct npipe_name *next;
    struct npipe *instances;
    char name[CIUKI_NPIPE_NAME_MAX];
    unsigned length, count, waiting;
    uint32_t mode, maximum, timeout, out_quota, in_quota;
    struct kwait waiters; /* WaitNamedPipe */
};
struct npipe {
    struct npipe *next;
    struct npipe_name *name;
    struct channel *channel;
    unsigned state, refs;
    uint32_t mode;            /* the name's INBOUND/OUTBOUND/MESSAGE, kept after it goes */
    bool server_open, client_open;
    uint32_t generation;      /* connection; a client description keeps it in `maximum` */
    uint32_t end_mode[2];     /* READ_MESSAGE | NOWAIT of each end */
    uint32_t cancel[2];
    struct npipe_ring ring[2]; /* ring[s] is read by side s */
};
static struct npipe_name *npipe_names;
static uint32_t npipe_generations;

static unsigned npipe_capacity(const struct npipe_ring *r) { return r->npages * 4096u; }
static uint8_t *npipe_at(const struct npipe_ring *r, unsigned pos)
{ return (uint8_t *)P2V(r->pages[pos / 4096u]) + pos % 4096u; }
static void npipe_ring_free(struct npipe_ring *r)
{
    for (unsigned i = 0; i < r->npages; i++) { pmm_free(r->pages[i]); desktop_objects.pages--; }
    r->npages = 0;
}
static int npipe_ring_alloc(struct npipe_ring *r, uint32_t quota)
{
    unsigned pages = quota > CIUKI_NPIPE_RING_MAX ? NPIPE_RING_PAGES : (quota + 4095u) / 4096u;
    if (!pages) pages = 1;
    for (r->npages = 0; r->npages < pages; r->npages++) {
        uint32_t page = pmm_alloc();
        if (!page) { npipe_ring_free(r); return -ENOMEM; }
        r->pages[r->npages] = page; desktop_objects.pages++;
    }
    return 0;
}
static void npipe_ring_clear(struct npipe_ring *r)
{
    r->head = r->bytes = r->msg_head = r->msg_count = 0;
    r->msg_open = 0; r->writing = false;
}
/* Copies between a pinned user range and the ring (no yield in between). */
static int npipe_copy(struct npipe_ring *r, unsigned pos, uint32_t address, unsigned n, bool to_ring)
{
    unsigned cap = npipe_capacity(r);
    while (n) {
        unsigned at = pos % cap, chunk = 4096u - at % 4096u;
        if (chunk > n) chunk = n;
        int e = to_ring ? copy_from_user(npipe_at(r, at), address, chunk)
                        : copy_to_user(address, npipe_at(r, at), chunk);
        if (e) return e;
        pos += chunk; address += chunk; n -= chunk;
    }
    return 0;
}
static char npipe_fold(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
static int npipe_read_name(const struct ciuki_npipe_args *a, char *out, unsigned *length)
{
    if (!a->name_bytes || a->name_bytes > CIUKI_NPIPE_NAME_MAX) return a->name_bytes ? -ENAMETOOLONG : -EINVAL;
    int e = copy_from_user(out, a->name, a->name_bytes);
    if (e) return e;
    for (unsigned i = 0; i < a->name_bytes; i++) {
        if (!out[i]) return -EINVAL;
        out[i] = npipe_fold(out[i]);
    }
    *length = a->name_bytes;
    return 0;
}
static struct npipe_name *npipe_lookup(const char *name, unsigned length)
{
    for (struct npipe_name *n = npipe_names; n; n = n->next)
        if (n->length == length && !memcmp(n->name, name, length)) return n;
    return 0;
}
/* A name lives while it has server instances (NT: the pipe FCB goes with
 * its last instance). fx-kfix-r7 (review P2-6): it leaves the namespace at
 * a count of 0 even while WaitNamedPipe callers still hold it; they see
 * the name gone (-ENOENT) and free it. A later CreateNamedPipe starts a
 * fresh name: its own mode, maximum, quotas, timeout and FIRST rule. */
static void npipe_name_put(struct npipe_name *n)
{
    if (n->count) return;
    struct npipe_name **at = &npipe_names;
    while (*at && *at != n) at = &(*at)->next;
    if (*at) *at = n->next;
    if (!n->waiting) kfree(n);
}
/* fx-pollherd: `events` are the poll events that may have become true on
 * this instance (ciuki/pollwait.h; 0: all, for a state change). Only the
 * native polls of this instance's two ends scan again; before, every
 * change called net_fd_changed(0, 0), every poller of the system. */
static void npipe_changed(struct npipe *np, uint32_t events)
{
    channel_wake(np->channel, 0);
    channel_wake(np->channel, 1);
    if (np->name) kwait_wake_all(&np->name->waiters);
    channel_poll(np->channel, 0, events);
    channel_poll(np->channel, 1, events);
    if (w32_changed_wake) w32_changed_wake();
}
static struct npipe *npipe_of(const struct desktop_description *d)
{ return d && d->kind == DESKTOP_CHANNEL && d->u.endpoint.channel ? d->u.endpoint.channel->npipe : 0; }
/* The state seen by this end: a client end of an earlier connection is
 * disconnected; a client whose server end closed sees CLOSING. */
static unsigned npipe_end_state(const struct npipe *np, const struct desktop_description *d)
{
    if (!d->u.endpoint.side) return np->state;
    if (d->maximum != np->generation) return CIUKI_NPIPE_DISCONNECTED;
    if (!np->server_open) return CIUKI_NPIPE_CLOSING;
    return np->state;
}
static bool npipe_end_readable(const struct npipe *np, unsigned side)
{
    return np->mode & (side ? CIUKI_NPIPE_OUTBOUND : CIUKI_NPIPE_INBOUND);
}

void npipe_release(struct desktop_description *d)
{
    struct channel *c = d->u.endpoint.channel;
    struct npipe *np = c->npipe;
    unsigned side = d->u.endpoint.side;
    if (!side) {
        np->server_open = false;
        struct npipe_name *n = np->name;
        if (n) {
            struct npipe **at = &n->instances;
            while (*at && *at != np) at = &(*at)->next;
            if (*at) *at = np->next;
            n->count--;
            kwait_wake_all(&n->waiters);
            np->name = 0;
            npipe_name_put(n);
        }
        /* The client keeps its buffered data; its writes see a closing pipe. */
        if (np->state == CIUKI_NPIPE_CONNECTED) np->state = CIUKI_NPIPE_CLOSING;
    } else if (d->maximum == np->generation && np->client_open) {
        np->client_open = false; c->open[1] = false;
        if (np->state == CIUKI_NPIPE_CONNECTED) np->state = CIUKI_NPIPE_CLOSING;
    }
    npipe_changed(np, 0);
    if (--np->refs) return;
    npipe_ring_free(&np->ring[0]);
    npipe_ring_free(&np->ring[1]);
    security_subject_put(c->subjects[0]);
    if (c->subjects[1]) security_subject_put(c->subjects[1]);
    desktop_objects.channels--;
    kfree(np);
    kfree(c);
}

static int npipe_install(struct process *p, struct desktop_description *d, uint32_t mode, int32_t *fd)
{
    int slot = desktop_fd_slot(p, 0);
    if (slot < 0) return slot;
    p->fds[slot] = (struct proc_fd){ &d->object, mode & CIUKI_NPIPE_CLOEXEC ? FD_CLOEXEC : 0 };
    if (net_fd_changed) net_fd_changed(p, (unsigned)slot);
    *fd = slot;
    return 0;
}
static uint32_t npipe_access_flags(uint32_t mode, bool server)
{
    bool read = server ? mode & CIUKI_NPIPE_INBOUND : mode & CIUKI_NPIPE_OUTBOUND;
    bool write = server ? mode & CIUKI_NPIPE_OUTBOUND : mode & CIUKI_NPIPE_INBOUND;
    return read && write ? O_RDWR : write ? O_WRONLY : O_RDONLY;
}

static int npipe_create(struct process *p, struct ciuki_npipe_args *a)
{
    char name[CIUKI_NPIPE_NAME_MAX]; unsigned length;
    uint32_t access = a->mode & (CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND);
    if (!access || (a->mode & ~(CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND | CIUKI_NPIPE_MESSAGE |
        CIUKI_NPIPE_READ_MESSAGE | CIUKI_NPIPE_NOWAIT | CIUKI_NPIPE_FIRST | CIUKI_NPIPE_CLOEXEC)))
        return -EINVAL;
    if ((a->mode & CIUKI_NPIPE_READ_MESSAGE) && !(a->mode & CIUKI_NPIPE_MESSAGE)) return -EINVAL;
    if (!a->instances || a->instances > CIUKI_NPIPE_INSTANCES_MAX) return -EINVAL;
    int e = npipe_read_name(a, name, &length);
    if (e) return e;
    if (desktop_objects.descriptions + FILE_OBJECTS > CIUKI_OPEN_DESCRIPTION_MAX - 2) return -ENFILE;
    if (desktop_fd_slot(p, 0) < 0) return -EMFILE;
    struct npipe_name *n = npipe_lookup(name, length);
    uint32_t shape = CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND | CIUKI_NPIPE_MESSAGE;
    if (n) {
        /* Wine server/named_pipe.c create_named_pipe and kernel32 tests
         * test_CreateNamedPipe_instances_must_match: the same access, no
         * FILE_FLAG_FIRST_PIPE_INSTANCE and a free instance; the first
         * instance's maximum governs; the type is per instance. */
        uint32_t access = CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND;
        if ((a->mode & CIUKI_NPIPE_FIRST) || (n->mode & access) != (a->mode & access)) return -EACCES;
        if (n->count >= n->maximum) return -EBUSY;
    }
    struct channel *c = kzalloc(sizeof(*c));
    struct npipe *np = c ? kzalloc(sizeof(*np)) : 0;
    struct desktop_description *d = np ? desktop_description_new(DESKTOP_CHANNEL, npipe_access_flags(a->mode, true)) : 0;
    struct npipe_name *fresh = d && !n ? kzalloc(sizeof(*fresh)) : 0;
    if (!d || (!n && !fresh)) e = -ENOMEM;
    if (!e) e = npipe_ring_alloc(&np->ring[0], a->in_quota);
    if (!e) e = npipe_ring_alloc(&np->ring[1], a->out_quota);
    if (!e) e = security_process_live(p) ? security_subject_get(p->subject) : -EACCES;
    if (e) {
        if (np) { npipe_ring_free(&np->ring[0]); npipe_ring_free(&np->ring[1]); }
        if (d) { d->u.endpoint.channel = 0; d->object.release(&d->object); }
        kfree(fresh); kfree(np); kfree(c);
        return e;
    }
    if (!n) {
        n = fresh;
        memcpy(n->name, name, length); n->length = length;
        n->mode = a->mode & shape; n->maximum = a->instances;
        n->timeout = a->timeout ? a->timeout : 50; /* CreateNamedPipe: zero means 50 ms */
        n->out_quota = a->out_quota; n->in_quota = a->in_quota;
        kwait_init(&n->waiters);
        n->next = npipe_names; npipe_names = n;
    }
    for (unsigned i = 0; i < 2; i++) { kwait_init(&c->changed[i]); kwait_init(&c->receive[i]); }
    c->npipe = np; c->open[0] = true; c->subjects[0] = p->subject;
    np->channel = c; np->name = n; np->mode = a->mode & shape; np->refs = 1; np->server_open = true;
    np->state = CIUKI_NPIPE_LISTENING;
    np->end_mode[0] = a->mode & (CIUKI_NPIPE_READ_MESSAGE | CIUKI_NPIPE_NOWAIT);
    np->cancel[0] = np->cancel[1] = 1;
    np->next = n->instances; n->instances = np; n->count++;
    d->u.endpoint.channel = c; d->u.endpoint.side = 0;
    desktop_objects.channels++;
    e = npipe_install(p, d, a->mode, &a->fd);
    if (e) { d->object.release(&d->object); return e; }
    kwait_wake_all(&n->waiters);
    return 0;
}

static struct npipe *npipe_listening(struct npipe_name *n)
{
    /* Wine find_available_server: the instance listening longest. */
    struct npipe *found = 0;
    for (struct npipe *np = n->instances; np; np = np->next)
        if (np->state == CIUKI_NPIPE_LISTENING && np->server_open) found = np;
    return found;
}
static int npipe_open(struct process *p, struct ciuki_npipe_args *a)
{
    char name[CIUKI_NPIPE_NAME_MAX]; unsigned length;
    if (a->mode & ~(CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND | CIUKI_NPIPE_CLOEXEC)) return -EINVAL;
    int e = npipe_read_name(a, name, &length);
    if (e) return e;
    struct npipe_name *n = npipe_lookup(name, length);
    if (!n) return -ENOENT;
    /* The client's reads need OUTBOUND data, its writes INBOUND. */
    if ((a->mode & ~CIUKI_NPIPE_CLOEXEC & ~n->mode)) return -EACCES;
    struct npipe *np = npipe_listening(n);
    if (!np) return -EBUSY;
    if (desktop_objects.descriptions + FILE_OBJECTS > CIUKI_OPEN_DESCRIPTION_MAX - 1) return -ENFILE;
    if (desktop_fd_slot(p, 0) < 0) return -EMFILE;
    uint32_t access = a->mode & (CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND);
    struct desktop_description *d = desktop_description_new(DESKTOP_CHANNEL,
        access == (CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND) ? O_RDWR : access == CIUKI_NPIPE_INBOUND ? O_WRONLY : O_RDONLY);
    if (!d) return -ENOMEM;
    e = security_process_live(p) ? security_subject_get(p->subject) : -EACCES;
    if (e) { d->object.release(&d->object); return e; }
    struct channel *c = np->channel;
    if (c->subjects[1]) security_subject_put(c->subjects[1]);
    c->subjects[1] = p->subject; c->open[1] = true;
    np->generation = ++npipe_generations ? npipe_generations : ++npipe_generations;
    np->state = CIUKI_NPIPE_CONNECTED; np->client_open = true; np->refs++;
    np->end_mode[1] = 0; /* a client end starts in byte-read, blocking mode */
    npipe_ring_clear(&np->ring[0]); npipe_ring_clear(&np->ring[1]);
    d->u.endpoint.channel = c; d->u.endpoint.side = 1; d->maximum = np->generation;
    e = npipe_install(p, d, a->mode, &a->fd);
    if (e) {
        d->object.release(&d->object);        /* closes the connection again */
        return e;
    }
    npipe_changed(np, 0);
    return 0;
}

/* generation: the connection the operation began on (fx-kfix-r7, review
 * P2-5). DisconnectNamedPipe and a new connection change it; the operation
 * then ends, as NT completes the pending I/O of a disconnected instance
 * with STATUS_PIPE_DISCONNECTED (Wine server/named_pipe.c). */
struct npipe_op { struct channel_operation op; struct npipe_ring *ring; bool streaming; uint32_t generation; };
static void npipe_cleanup(void *arg)
{
    struct npipe_op *o = arg;
    struct npipe *np = o->op.endpoint->u.endpoint.channel->npipe;
    /* A writer torn down inside a streamed message ends that message where
     * it stopped, so the reader is not left waiting for its remainder. Not
     * after a disconnection: the ring then belongs to the next connection. */
    if (o->streaming && o->ring->writing && np && np->generation == o->generation) {
        struct npipe_ring *r = o->ring;
        if (r->msg_count) r->msg[(r->msg_head + r->msg_count - 1) % CIUKI_NPIPE_MESSAGES_MAX] -= r->msg_open;
        r->msg_open = 0; r->writing = false;
        npipe_changed(np, 0);
    }
    channel_cleanup(&o->op);
}
static struct npipe_op *npipe_begin(struct process *p, struct desktop_description *d)
{
    struct npipe_op *o = kzalloc(sizeof(*o));
    if (!o) return 0;
    o->op.endpoint = d; o->op.process = p;
    struct npipe *np = d->u.endpoint.channel->npipe;
    o->generation = np ? np->generation : 0;
    d->object.retain(&d->object);
    struct proc_thread *t = proc_thread_for(g_current);
    if (t) { t->operation = &o->op; t->cleanup = npipe_cleanup; }
    return o;
}
static int npipe_end(struct npipe_op *o, int rc)
{
    struct proc_thread *t = proc_thread_for(g_current);
    if (t) { t->operation = 0; t->cleanup = 0; }
    npipe_cleanup(o);
    return rc;
}
struct npipe_wait { struct npipe_op *o; struct npipe *np; unsigned side, want; uint32_t cancel, generation; int kind; };
enum { NPIPE_WAIT_READ, NPIPE_WAIT_WRITE, NPIPE_WAIT_LISTEN };
/* Bytes a read of `want` may take now from ring r in mode m (0 = wait). */
static unsigned npipe_read_ready(const struct npipe_ring *r, bool message_type, bool message_read, unsigned want, bool *more)
{
    *more = false;
    if (!message_type || !message_read) return r->bytes < want ? r->bytes : want;
    if (!r->msg_count) return 0;
    uint32_t left = r->msg[r->msg_head];
    unsigned n = left < want ? left : want;
    if (r->bytes >= n) { *more = n < left; return n; }
    /* A message larger than the ring: hand over what fits once it is full. */
    if (r->bytes == npipe_capacity(r)) { *more = true; return r->bytes; }
    return 0;
}
static bool npipe_ready(void *ctx)
{
    struct npipe_wait *w = ctx; struct npipe *np = w->np;
    struct desktop_description *d = w->o->op.endpoint;
    if (channel_interrupted(w->o->op.process) || (w->cancel && np->cancel[w->side] != w->cancel)) return true;
    unsigned state = npipe_end_state(np, d);
    if (w->kind == NPIPE_WAIT_LISTEN) return state != CIUKI_NPIPE_LISTENING;
    if (np->generation != w->generation) return true;   /* the connection ended */
    if (state != CIUKI_NPIPE_CONNECTED) return true;
    struct npipe_ring *r = &np->ring[w->kind == NPIPE_WAIT_READ ? w->side : w->side ^ 1];
    if (w->kind == NPIPE_WAIT_READ) {
        bool more, message = np->mode & CIUKI_NPIPE_MESSAGE;
        if (r->msg_count && !r->msg[r->msg_head]) return true; /* an empty message */
        return npipe_read_ready(r, message, np->end_mode[w->side] & CIUKI_NPIPE_READ_MESSAGE, w->want, &more) != 0;
    }
    return !r->writing && npipe_capacity(r) - r->bytes >= w->want && r->msg_count < CIUKI_NPIPE_MESSAGES_MAX;
}
static int npipe_state_error(unsigned state, bool write)
{
    return state == CIUKI_NPIPE_LISTENING ? -EINPROGRESS : state == CIUKI_NPIPE_DISCONNECTED ? -ENOTCONN :
        state == CIUKI_NPIPE_CLOSING ? -EPIPE : write ? -EPIPE : 0;
}
static bool npipe_nowait(const struct npipe *np, const struct desktop_description *d, uint32_t mode)
{ return (mode & CIUKI_NPIPE_NOWAIT) || (np->end_mode[d->u.endpoint.side] & CIUKI_NPIPE_NOWAIT) || (d->flags & O_NONBLOCK); }
static bool npipe_live(struct process *p, struct channel *c, unsigned side)
{ return security_process_live(p) && security_subject_matches(c->subjects[side], p); }

static int npipe_read(struct process *p, struct desktop_description *d, struct ciuki_npipe_args *a)
{
    struct npipe *np = npipe_of(d); struct channel *c = d->u.endpoint.channel;
    unsigned side = d->u.endpoint.side;
    if (!npipe_end_readable(np, side) || (d->flags & O_ACCMODE) == O_WRONLY) return -EBADF;
    if (a->bytes > CIUKI_IO_MAX) return -EINVAL;
    if (!npipe_live(p, c, side)) return -EACCES;
    struct npipe_op *o = npipe_begin(p, d);
    if (!o) return -ENOMEM;
    struct npipe_ring *r = &np->ring[side];
    bool message = np->mode & CIUKI_NPIPE_MESSAGE;
    unsigned cap = npipe_capacity(r);
    struct npipe_wait w = { o, np, side, a->bytes < cap ? a->bytes : cap, a->cancel, o->generation, NPIPE_WAIT_READ };
    if (!w.want && !message) return npipe_end(o, 0);
    /* fx-kfix-r7 (review P1-2): ua_pin can block (paging, a protection
     * transaction). Pin the whole window a read can take (at most one ring)
     * before looking at the ring, as channel_pipe_rw does: every check below
     * and the copy then run with no yield in between. */
    if (w.want) {
        int e = ua_pin(p->memory, &o->op.pin, a->buffer, w.want, true);
        if (e) return npipe_end(o, e);
        o->op.pinned = true;
    }
    for (;;) {
        if (channel_interrupted(p)) return npipe_end(o, -EINTR);
        if (a->cancel && np->cancel[side] != a->cancel) return npipe_end(o, -ECANCELED);
        unsigned state = npipe_end_state(np, d);
        if (state == CIUKI_NPIPE_LISTENING || state == CIUKI_NPIPE_DISCONNECTED)
            return npipe_end(o, npipe_state_error(state, false));
        if (np->generation != o->generation) return npipe_end(o, -ENOTCONN);   /* review P2-5 */
        bool more, mread = np->end_mode[side] & CIUKI_NPIPE_READ_MESSAGE;
        /* Zero-length messages: consumed by a message read, skipped by a byte read. */
        while (message && r->msg_count && !r->msg[r->msg_head] &&
               !(r->writing && r->msg_count == 1)) {
            r->msg_head = (r->msg_head + 1) % CIUKI_NPIPE_MESSAGES_MAX; r->msg_count--;
            if (mread) { a->result = 0; a->message = 0; npipe_changed(np, POLLOUT); return npipe_end(o, 0); }
        }
        if (message && mread && !w.want && r->msg_count) {
            a->result = 0; a->message = r->msg[r->msg_head];
            if (a->message) a->state |= CIUKI_NPIPE_MORE;
            return npipe_end(o, 0);
        }
        unsigned n = npipe_read_ready(r, message, mread, w.want, &more);
        if (n) {
            int e = npipe_copy(r, r->head, a->buffer, n, false);
            if (e) return npipe_end(o, e);
            r->head = (r->head + n) % cap; r->bytes -= n;
            unsigned left = 0;
            if (message) {
                unsigned take = n;
                while (take || (r->msg_count && !r->msg[r->msg_head] && !mread && !(r->writing && r->msg_count == 1))) {
                    uint32_t *m = &r->msg[r->msg_head];
                    unsigned part = *m < take ? *m : take;
                    *m -= part; take -= part;
                    if (*m || (r->writing && r->msg_count == 1)) { left = *m; break; }
                    r->msg_head = (r->msg_head + 1) % CIUKI_NPIPE_MESSAGES_MAX; r->msg_count--;
                    if (mread) break;
                }
            }
            a->result = n; a->message = mread ? left : 0;
            if (mread && left) a->state |= CIUKI_NPIPE_MORE;
            npipe_changed(np, POLLOUT);   /* a read frees space for the writer */
            return npipe_end(o, 0);
        }
        if (state == CIUKI_NPIPE_CLOSING && !r->bytes && !r->msg_count) return npipe_end(o, -EPIPE);
        if (npipe_nowait(np, d, a->mode)) return npipe_end(o, -EAGAIN);
        kwait_wait_until(&c->changed[side], npipe_ready, &w, UINT64_MAX);
    }
}

static int npipe_write(struct process *p, struct desktop_description *d, struct ciuki_npipe_args *a)
{
    struct npipe *np = npipe_of(d); struct channel *c = d->u.endpoint.channel;
    unsigned side = d->u.endpoint.side;
    if (!npipe_end_readable(np, side ^ 1) || (d->flags & O_ACCMODE) == O_RDONLY) return -EBADF;
    if (a->bytes > CIUKI_IO_MAX) return -EINVAL;
    if (!npipe_live(p, c, side)) return -EACCES;
    bool message = np->mode & CIUKI_NPIPE_MESSAGE;
    if (!a->bytes && !message) { a->result = 0; return 0; }
    struct npipe_op *o = npipe_begin(p, d);
    if (!o) return -ENOMEM;
    struct npipe_ring *r = &np->ring[side ^ 1];
    o->ring = r;
    unsigned cap = npipe_capacity(r);
    /* Messages and writes that fit are published whole (atomic); larger ones stream. */
    struct npipe_wait w = { o, np, side, a->bytes < cap ? a->bytes : cap, a->cancel, o->generation, NPIPE_WAIT_WRITE };
    uint32_t done = 0;
    for (;;) {
        /* fx-kfix-r7 (review P1-2): the next chunk's source stays pinned
         * across the checks and the copy. ua_pin can block, so after a new
         * pin everything is checked again from the top: another writer, a
         * reader, a DisconnectNamedPipe or a new connection may have run. */
        uint32_t chunk = a->bytes - done < cap ? a->bytes - done : cap;
        uint32_t from = a->buffer + done;
        if (chunk && (!o->op.pinned || o->op.pin.base != from || o->op.pin.end - o->op.pin.base < chunk)) {
            if (o->op.pinned) { ua_unpin(p->memory, &o->op.pin); o->op.pinned = false; }
            int e = ua_pin(p->memory, &o->op.pin, from, chunk, false);
            if (e) { a->result = done; return npipe_end(o, done ? 0 : e); }
            o->op.pinned = true;
        }
        if (channel_interrupted(p) || (a->cancel && np->cancel[side] != a->cancel)) {
            int e = channel_interrupted(p) ? -EINTR : -ECANCELED;
            if (done) { a->result = done; e = 0; }
            return npipe_end(o, e);   /* npipe_cleanup ends a streamed message */
        }
        unsigned state = npipe_end_state(np, d);
        if (state != CIUKI_NPIPE_CONNECTED || np->generation != o->generation) {
            /* Review P2-5: never into the next connection's ring. */
            if (done) { a->result = done; return npipe_end(o, 0); }
            return npipe_end(o, state != CIUKI_NPIPE_CONNECTED ? npipe_state_error(state, true) : -ENOTCONN);
        }
        bool owner = o->streaming;
        unsigned space = cap - r->bytes, n = chunk;
        bool can = owner ? space != 0
                         : !r->writing && r->msg_count < (message ? CIUKI_NPIPE_MESSAGES_MAX : UINT32_MAX) && space >= w.want;
        if (can) {
            if (n > space) n = space;
            int e = n ? npipe_copy(r, r->head + r->bytes, from, n, true) : 0;
            if (e) { a->result = done; return npipe_end(o, done ? 0 : e); }
            if (message && !owner) {
                r->msg[(r->msg_head + r->msg_count) % CIUKI_NPIPE_MESSAGES_MAX] = a->bytes;
                r->msg_count++; r->msg_open = a->bytes; r->writing = true; o->streaming = true;
            }
            r->bytes += n; done += n;
            if (o->streaming) r->msg_open -= n;
            npipe_changed(np, POLLIN);    /* a write gives the reader data */
            if (done == a->bytes) {
                if (o->streaming) { r->writing = false; o->streaming = false; }
                a->result = done;
                return npipe_end(o, 0);
            }
            if (!message && (npipe_nowait(np, d, a->mode))) { a->result = done; return npipe_end(o, 0); }
            w.want = 1;
            continue;
        }
        /* A nonblocking message write never leaves half a message behind. */
        if (npipe_nowait(np, d, a->mode) && !o->streaming) {
            if (done) { a->result = done; return npipe_end(o, 0); }
            return npipe_end(o, -EAGAIN);
        }
        kwait_wait_until(&c->changed[side], npipe_ready, &w, UINT64_MAX);
    }
}

static int npipe_listen(struct process *p, struct desktop_description *d, struct ciuki_npipe_args *a)
{
    struct npipe *np = npipe_of(d); struct channel *c = d->u.endpoint.channel;
    if (d->u.endpoint.side) return -ENOTTY;           /* STATUS_ILLEGAL_FUNCTION */
    if (!npipe_live(p, c, 0)) return -EACCES;
    if (np->state == CIUKI_NPIPE_CONNECTED) return -EISCONN;
    if (np->state == CIUKI_NPIPE_CLOSING) return -EPIPE;
    bool fresh = np->state == CIUKI_NPIPE_DISCONNECTED;
    if (fresh) { np->state = CIUKI_NPIPE_LISTENING; npipe_changed(np, 0); }
    /* Nonblocking mode: success the first time after a disconnection (the
     * instance is available again), otherwise "listening". */
    if (npipe_nowait(np, d, a->mode)) return fresh && !(a->mode & CIUKI_NPIPE_NOWAIT) ? 0 : -EAGAIN;
    struct npipe_op *o = npipe_begin(p, d);
    if (!o) return -ENOMEM;
    struct npipe_wait w = { o, np, 0, 0, a->cancel, 0, NPIPE_WAIT_LISTEN };
    for (;;) {
        if (channel_interrupted(p)) return npipe_end(o, -EINTR);
        if (a->cancel && np->cancel[0] != a->cancel) return npipe_end(o, -ECANCELED);
        if (np->state == CIUKI_NPIPE_CONNECTED) return npipe_end(o, 0);
        if (np->state == CIUKI_NPIPE_CLOSING) return npipe_end(o, 0); /* a client came and went */
        if (np->state != CIUKI_NPIPE_LISTENING) return npipe_end(o, -ENOTCONN);
        kwait_wait_until(&c->changed[0], npipe_ready, &w, UINT64_MAX);
    }
}

static int npipe_disconnect(struct process *p, struct desktop_description *d)
{
    struct npipe *np = npipe_of(d);
    if (d->u.endpoint.side) return -ENOTTY;
    if (!npipe_live(p, d->u.endpoint.channel, 0)) return -EACCES;
    if (np->state == CIUKI_NPIPE_LISTENING) return -EINPROGRESS;
    if (np->state == CIUKI_NPIPE_DISCONNECTED) return -ENOTCONN;
    /* Wine FSCTL_PIPE_DISCONNECT: all buffered data is lost; the client
     * end stays open but no longer reaches this instance. */
    npipe_ring_clear(&np->ring[0]); npipe_ring_clear(&np->ring[1]);
    np->state = CIUKI_NPIPE_DISCONNECTED;
    np->client_open = false;
    np->generation = ++npipe_generations ? npipe_generations : ++npipe_generations;
    np->channel->open[1] = false;
    np->cancel[1]++;
    npipe_changed(np, 0);
    return 0;
}

struct npipe_name_wait { struct npipe_name *n; struct process *p; };
static bool npipe_name_ready(void *ctx)
{
    struct npipe_name_wait *w = ctx;
    return !w->n->count || npipe_listening(w->n) || channel_interrupted(w->p);
}
static int npipe_wait(struct process *p, struct ciuki_npipe_args *a)
{
    char name[CIUKI_NPIPE_NAME_MAX]; unsigned length;
    int e = npipe_read_name(a, name, &length);
    if (e) return e;
    struct npipe_name *n = npipe_lookup(name, length);
    if (!n) return -ENOENT;
    if (npipe_listening(n)) return 0;
    uint32_t ms = a->timeout ? a->timeout : n->timeout;
    uint64_t deadline = ms == UINT32_MAX ? UINT64_MAX : deadline_after_ms(ms);
    struct npipe_name_wait w = { n, p };
    n->waiting++;
    for (;;) {
        if (!n->count) { e = -ENOENT; break; }
        if (npipe_listening(n)) { e = 0; break; }
        if (channel_interrupted(p)) { e = -EINTR; break; }
        if (deadline != UINT64_MAX && g_ticks >= deadline) { e = -ETIMEDOUT; break; }
        kwait_wait_until(&n->waiters, npipe_name_ready, &w, deadline);
    }
    n->waiting--;
    npipe_name_put(n);
    return e;
}

/* fx-kfix-r7 (review P1-3): PeekNamedPipe keeps its description (and so
 * the pipe and its rings) retained across the blocking pin, as read and
 * write do (npipe_begin), and looks at the pipe only after the pin: a
 * CloseHandle on another thread, a reader or a disconnection may run
 * while ua_pin waits.
 * fx-kfix2 (review P2-4): Windows peeks into a temporary buffer and writes
 * only the bytes it read into the caller's (Wine dlls/kernelbase/sync.c
 * PeekNamedPipe: FSCTL_PIPE_PEEK into a heap FILE_PIPE_PEEK_BUFFER, then
 * memcpy of io.Information - header bytes). So only the bytes to copy are
 * pinned: an empty pipe never touches the buffer, and a declared size past
 * the mapping is no fault. The pin can block, so the state is looked at
 * again after it; a pin too short for what is there now pins again. */
static int npipe_peek_pin(struct process *p, struct npipe_op *o, uint32_t buffer, unsigned n, unsigned *pinned)
{
    if (o->op.pinned) { ua_unpin(p->memory, &o->op.pin); o->op.pinned = false; }
    int e = ua_pin(p->memory, &o->op.pin, buffer, n, true);
    if (e) return e;
    o->op.pinned = true; *pinned = n;
    return 0;
}
static int npipe_peek(struct process *p, struct desktop_description *d, struct ciuki_npipe_args *a)
{
    struct npipe *np = npipe_of(d);
    unsigned side = d->u.endpoint.side;
    if (!npipe_live(p, d->u.endpoint.channel, side)) return -EACCES;
    struct npipe_op *o = npipe_begin(p, d);
    if (!o) return -ENOMEM;
    struct npipe_ring *r = &np->ring[side];
    unsigned window = a->bytes < npipe_capacity(r) ? a->bytes : npipe_capacity(r), pinned = 0;
    for (;;) {
        if (!npipe_live(p, d->u.endpoint.channel, side)) return npipe_end(o, -EACCES);
        unsigned state = npipe_end_state(np, d);
        if (state == CIUKI_NPIPE_LISTENING || state == CIUKI_NPIPE_DISCONNECTED)
            return npipe_end(o, npipe_state_error(state, false));
        bool message = np->mode & CIUKI_NPIPE_MESSAGE;
        if (state == CIUKI_NPIPE_CLOSING && !r->bytes && !r->msg_count) return npipe_end(o, -EPIPE);
        /* NT FSCTL_PIPE_PEEK: a message pipe shows the first message only. */
        uint32_t head = message && r->msg_count ? r->msg[r->msg_head] : r->bytes;
        if (head > r->bytes) head = r->bytes;
        unsigned n = window < head ? window : head;
        if (n > pinned) {
            int e = npipe_peek_pin(p, o, a->buffer, n, &pinned);
            if (e) return npipe_end(o, e);
            continue;                       /* the pin may have blocked: look again */
        }
        if (n) {
            int e = npipe_copy(r, r->head, a->buffer, n, false);
            if (e) return npipe_end(o, e);
        }
        a->result = n; a->available = r->bytes;
        a->message = message && r->msg_count ? r->msg[r->msg_head] - n : 0;
        if (a->message) a->state |= CIUKI_NPIPE_MORE;
        return npipe_end(o, 0);
    }
}
/* PeekNamedPipe on an anonymous pipe (CreatePipe): bytes only. The same
 * retention, order and copy-sized pin as npipe_peek (fx-kfix-r7, review
 * P1-3; fx-kfix2, review P2-4). */
static int npipe_peek_anonymous(struct process *p, struct desktop_description *d, struct ciuki_npipe_args *a)
{
    struct channel *c = d->u.endpoint.channel;
    if (d->u.endpoint.side) return -EBADF;
    if (!security_process_live(p) || !security_subject_matches(c->subjects[0], p)) return -EACCES;
    struct npipe_op *o = npipe_begin(p, d);
    if (!o) return -ENOMEM;
    unsigned window = a->bytes < 4096u ? a->bytes : 4096u, pinned = 0;
    for (;;) {
        if (!security_process_live(p) || !security_subject_matches(c->subjects[0], p)) return npipe_end(o, -EACCES);
        if (!c->pipe_bytes && (!c->open[1] || c->revoked[1])) return npipe_end(o, -EPIPE);
        unsigned n = window < c->pipe_bytes ? window : c->pipe_bytes;
        if (n > pinned) {
            int e = npipe_peek_pin(p, o, a->buffer, n, &pinned);
            if (e) return npipe_end(o, e);
            continue;
        }
        if (n) {
            unsigned first = n < 4096 - c->pipe_head ? n : 4096 - c->pipe_head;
            int e = copy_to_user(a->buffer, c->pipe_buffer + c->pipe_head, first);
            if (!e && first < n) e = copy_to_user(a->buffer + first, c->pipe_buffer, n - first);
            if (e) return npipe_end(o, e);
        }
        a->result = n; a->available = c->pipe_bytes; a->message = 0;
        return npipe_end(o, 0);
    }
}

static int npipe_info(struct desktop_description *d, struct ciuki_npipe_args *a)
{
    struct npipe *np = npipe_of(d);
    unsigned side = d->u.endpoint.side;
    struct npipe_name *n = np->name;
    a->mode = np->mode | np->end_mode[side] | (side ? 0 : CIUKI_NPIPE_SERVER);
    if (side && d->maximum != np->generation) a->mode &= ~(CIUKI_NPIPE_READ_MESSAGE | CIUKI_NPIPE_NOWAIT);
    a->instances = n ? n->maximum : 0;
    a->result = n ? n->count : 0;
    a->out_quota = n ? n->out_quota : 0; a->in_quota = n ? n->in_quota : 0;
    a->timeout = n ? n->timeout : 0;
    a->state = npipe_end_state(np, d);
    a->cancel = np->cancel[side];
    a->available = np->ring[side].bytes;
    a->message = np->ring[side ^ 1].bytes; /* FlushFileBuffers waits for the peer to drain */
    return 0;
}
static int npipe_set_state(struct desktop_description *d, struct ciuki_npipe_args *a)
{
    struct npipe *np = npipe_of(d);
    unsigned side = d->u.endpoint.side;
    if (a->mode & ~(CIUKI_NPIPE_READ_MESSAGE | CIUKI_NPIPE_NOWAIT)) return -EINVAL;
    if ((a->mode & CIUKI_NPIPE_READ_MESSAGE) && !(np->mode & CIUKI_NPIPE_MESSAGE)) return -EINVAL;
    if (side && d->maximum != np->generation) return -ENOTCONN;
    np->end_mode[side] = a->mode;
    npipe_changed(np, 0);
    return 0;
}

int npipe_poll_events(struct desktop_description *d)
{
    struct npipe *np = npipe_of(d);
    unsigned side = d->u.endpoint.side, state = npipe_end_state(np, d);
    if (state == CIUKI_NPIPE_LISTENING) return 0;
    if (state == CIUKI_NPIPE_DISCONNECTED) return POLLHUP | POLLERR;
    const struct npipe_ring *in = &np->ring[side], *out = &np->ring[side ^ 1];
    int events = in->bytes || in->msg_count ? POLLIN : 0;
    if (state == CIUKI_NPIPE_CLOSING) return events | POLLIN | POLLHUP;
    if (npipe_end_readable(np, side ^ 1) && !out->writing && out->bytes < npipe_capacity(out)) events |= POLLOUT;
    return events;
}
/* Plain read()/write() on a named pipe end: the end's read mode, blocking
 * unless the end or the descriptor is nonblocking; returns -errno or bytes. */
int npipe_rw(struct process *p, struct desktop_description *d, uint32_t address, uint32_t bytes, bool write)
{
    struct ciuki_npipe_args a = { .buffer = address, .bytes = bytes };
    int e = write ? npipe_write(p, d, &a) : npipe_read(p, d, &a);
    if (!write && e == -EPIPE) return 0;  /* end of file for POSIX readers */
    return e ? e : (int)a.result;
}

int npipe_syscall(struct process *p, uint32_t address)
{
    struct ciuki_npipe_args a;
    struct ua_pin pin;
    int e = ua_pin(p->memory, &pin, address, sizeof(a), true);
    if (e) return e;
    e = copy_from_user(&a, address, sizeof(a));
    if (!e && (a.version != CIUKI_NPIPE_VERSION || a.size != sizeof(a))) e = -EINVAL;
    if (e) { ua_unpin(p->memory, &pin); return e; }
    ua_unpin(p->memory, &pin);
    a.result = a.available = a.message = 0; a.state = 0;
    uint32_t generation = 0;
    struct desktop_description *d = 0;
    if (a.action != CIUKI_NPIPE_CREATE && a.action != CIUKI_NPIPE_OPEN && a.action != CIUKI_NPIPE_WAIT) {
        d = desktop_fd(p, a.fd);
        if (!d || d->kind != DESKTOP_CHANNEL) return -EBADF;
        if (!npipe_of(d)) {
            if (a.action == CIUKI_NPIPE_PEEK && channel_is_pipe(d)) e = npipe_peek_anonymous(p, d, &a);
            else return channel_is_pipe(d) ? -ENOTTY : -EBADF;
            goto out;
        }
    }
    if (!security_process_live(p)) return -EACCES;
    if (d) generation = npipe_of(d)->cancel[d->u.endpoint.side];
    switch (a.action) {
    case CIUKI_NPIPE_CREATE: e = npipe_create(p, &a); break;
    case CIUKI_NPIPE_OPEN: e = npipe_open(p, &a); break;
    case CIUKI_NPIPE_LISTEN: e = npipe_listen(p, d, &a); break;
    case CIUKI_NPIPE_DISCONNECT: e = npipe_disconnect(p, d); break;
    case CIUKI_NPIPE_WAIT: e = npipe_wait(p, &a); break;
    case CIUKI_NPIPE_PEEK: e = npipe_peek(p, d, &a); break;
    case CIUKI_NPIPE_INFO: e = npipe_info(d, &a); break;
    case CIUKI_NPIPE_SET_STATE: e = npipe_set_state(d, &a); break;
    case CIUKI_NPIPE_READ: e = npipe_read(p, d, &a); break;
    case CIUKI_NPIPE_WRITE: e = npipe_write(p, d, &a); break;
    case CIUKI_NPIPE_CANCEL: {
        struct npipe *np = npipe_of(d);
        unsigned side = d->u.endpoint.side;
        if (++np->cancel[side] == 0) np->cancel[side] = 1;
        a.cancel = np->cancel[side];
        npipe_changed(np, 0);
        e = 0; break;
    }
    default: return -EINVAL;
    }
out:
    /* The record goes back on failure too: a refused nonblocking call
     * reports the end's cancel generation for the caller's later wait. */
    if (generation && a.action != CIUKI_NPIPE_CANCEL && a.action != CIUKI_NPIPE_INFO) a.cancel = generation;
    int c = copy_to_user(address, &a, sizeof(a));
    if (c && !e && (a.action == CIUKI_NPIPE_CREATE || a.action == CIUKI_NPIPE_OPEN)) desktop_close(p, a.fd);
    return c ? c : e;
}
