/* fx-gap61 w32r3: Win32 mailslots (\\.\mailslot\NAME), call 105.
 * Included by channel.c after channel_npipe.inc (struct channel, channel_wake,
 * channel_interrupted, desktop descriptions).
 *
 * Semantics follow the Windows mailslot file system as Wine 10.0 models it
 * (server/mailslot.c, dlls/kernel32/sync.c CreateMailslotW, GetMailslotInfo,
 * SetMailslotInfo) and the Platform SDK (January 1999) / Microsoft Learn
 * Mailslot documentation (docs/validation/fx-gap61-w32r3-kobj.md):
 * - a mailslot is a one-way, many-writer, one-reader message queue with a
 *   name in a global namespace (case-insensitive); the server creates it and
 *   reads; the name lives as long as the server handle and is gone when it
 *   closes, with the queued messages;
 * - every client write is exactly one message (a zero-length write too); a
 *   read returns exactly one message; a buffer smaller than the next message
 *   fails and leaves it queued (Wine reselect_mailslot STATUS_BUFFER_TOO_SMALL);
 * - the read timeout (CreateMailslot lReadTimeout, SetMailslotInfo) is in
 *   milliseconds: 0 returns at once, MAILSLOT_WAIT_FOREVER never expires; an
 *   expired read fails (Win32 ERROR_SEM_TIMEOUT, kernel32's mapping of ETIMEDOUT);
 * - GetMailslotInfo reports the maximum message size, the next message's size
 *   (MAILSLOT_NO_MESSAGE when empty), the message count and the timeout.
 * Message storage is bounded (CIUKI_MAILSLOT_*_MAX): a message is a page
 * array of at most 64 KiB, a mailslot queues at most 256 messages and 64
 * pages, and the system has at most 64 mailslot names.
 * SPDX-License-Identifier: GPL-2.0-only */
#define MS_MESSAGE_PAGES (CIUKI_MAILSLOT_MESSAGE_MAX / 4096u)
struct ms_message {
    struct ms_message *next;
    uint32_t bytes, npages, pages[MS_MESSAGE_PAGES];
};
struct mailslot {
    struct mailslot *next;
    char name[CIUKI_MAILSLOT_NAME_MAX];
    unsigned length;
    uint32_t max_message, timeout, cancel;
    struct ms_message *head, *tail;
    unsigned count, pages, refs;
    struct kwait waiters; /* readers */
    struct channel *server;
    bool server_open;
    /* fx-pollherd: the native poll entries of every end (server and
     * clients); the key tells readers (POLLIN) from writers (POLLOUT). */
    struct poll_head poll;
};
static struct mailslot *mailslots;
static unsigned mailslot_count;

static void ms_message_free(struct ms_message *m)
{
    for (unsigned i = 0; i < m->npages; i++) { pmm_free(m->pages[i]); desktop_objects.pages--; }
    kfree(m);
}
static struct mailslot *mailslot_of(const struct desktop_description *d)
{ return d && d->kind == DESKTOP_CHANNEL && d->u.endpoint.channel ? d->u.endpoint.channel->mailslot : 0; }
/* fx-pollherd: `events` as for npipe_changed: only this mailslot's native
 * polls scan again (before: net_fd_changed(0, 0), every poller). */
static void mailslot_changed(struct mailslot *m, uint32_t events)
{
    kwait_wake_all(&m->waiters);
    if (m->server) channel_wake(m->server, 0);
    uint32_t f = irq_save();
    poll_wake(&m->poll, events);
    irq_restore(f);
    if (w32_changed_wake) w32_changed_wake();
}
struct poll_head *mailslot_poll_head(struct desktop_description *d) { return &mailslot_of(d)->poll; }
static struct mailslot *mailslot_lookup(const char *name, unsigned length)
{
    for (struct mailslot *m = mailslots; m; m = m->next)
        if (m->length == length && !memcmp(m->name, name, length)) return m;
    return 0;
}
static int mailslot_read_name(const struct ciuki_mailslot_args *a, char *out, unsigned *length)
{
    if (!a->name_bytes || a->name_bytes > CIUKI_MAILSLOT_NAME_MAX) return a->name_bytes ? -ENAMETOOLONG : -EINVAL;
    int e = copy_from_user(out, a->name, a->name_bytes);
    if (e) return e;
    for (unsigned i = 0; i < a->name_bytes; i++) {
        if (!out[i]) return -EINVAL;
        out[i] = npipe_fold(out[i]);
    }
    *length = a->name_bytes;
    return 0;
}
static void mailslot_put(struct mailslot *m)
{
    if (--m->refs) return;
    while (m->head) { struct ms_message *n = m->head->next; ms_message_free(m->head); m->head = n; }
    kfree(m);
}

/* The last reference of an end's description (channel_release). */
void mailslot_release(struct desktop_description *d)
{
    struct channel *c = d->u.endpoint.channel;
    struct mailslot *m = c->mailslot;
    if (!d->u.endpoint.side) {
        /* The name goes at once; writers see a vanished mailslot. */
        m->server_open = false; m->server = 0; c->open[0] = false;
        struct mailslot **at = &mailslots;
        while (*at && *at != m) at = &(*at)->next;
        if (*at) { *at = m->next; mailslot_count--; }
        while (m->head) { struct ms_message *n = m->head->next; ms_message_free(m->head); m->head = n; }
        m->count = m->pages = 0; m->tail = 0;
        mailslot_changed(m, 0);       /* writers: POLLERR | POLLHUP */
    } else
        c->open[1] = false;
    security_subject_put(c->subjects[d->u.endpoint.side]);
    desktop_objects.channels--;
    kfree(c);
    mailslot_put(m);
}

static int mailslot_install(struct process *p, struct desktop_description *d, uint32_t mode, int32_t *fd)
{
    int slot = desktop_fd_slot(p, 0);
    if (slot < 0) return slot;
    p->fds[slot] = (struct proc_fd){ &d->object, mode & CIUKI_MAILSLOT_CLOEXEC ? FD_CLOEXEC : 0 };
    if (net_fd_changed) net_fd_changed(p, (unsigned)slot);
    *fd = slot;
    return 0;
}
/* A fresh end: a channel carrying the mailslot, its retained subject and a
 * description whose last release is mailslot_release. */
static int mailslot_end(struct process *p, struct mailslot *m, unsigned side, struct desktop_description **out)
{
    if (desktop_objects.descriptions + FILE_OBJECTS > CIUKI_OPEN_DESCRIPTION_MAX - 1) return -ENFILE;
    struct channel *c = kzalloc(sizeof(*c));
    if (!c) return -ENOMEM;
    struct desktop_description *d = desktop_description_new(DESKTOP_CHANNEL, side ? O_WRONLY : O_RDONLY);
    if (!d) { kfree(c); return -ENOMEM; }
    int e = security_process_live(p) ? security_subject_get(p->subject) : -EACCES;
    if (e) { kfree(c); d->u.endpoint.channel = 0; d->object.release(&d->object); return e; }
    for (unsigned i = 0; i < 2; i++) { kwait_init(&c->changed[i]); kwait_init(&c->receive[i]); }
    c->mailslot = m; c->open[side] = true; c->subjects[side] = p->subject;
    m->refs++;
    d->u.endpoint.channel = c; d->u.endpoint.side = side;
    desktop_objects.channels++;
    *out = d;
    return 0;
}

static int mailslot_create(struct process *p, struct ciuki_mailslot_args *a)
{
    char name[CIUKI_MAILSLOT_NAME_MAX]; unsigned length;
    if (a->mode & ~CIUKI_MAILSLOT_CLOEXEC) return -EINVAL;
    int e = mailslot_read_name(a, name, &length);
    if (e) return e;
    if (mailslot_lookup(name, length)) return -EEXIST;
    if (mailslot_count >= CIUKI_MAILSLOTS_MAX) return -ENOSPC;
    if (desktop_fd_slot(p, 0) < 0) return -EMFILE;
    struct mailslot *m = kzalloc(sizeof(*m));
    if (!m) return -ENOMEM;
    memcpy(m->name, name, length); m->length = length;
    m->max_message = a->max_message; m->timeout = a->timeout;
    kwait_init(&m->waiters);
    m->refs = 1; /* held by the registry/server end until mailslot_end takes its own */
    struct desktop_description *d = 0;
    e = mailslot_end(p, m, 0, &d);
    if (e) { kfree(m); return e; }
    m->refs--;   /* the end's reference replaces the construction one */
    m->server = d->u.endpoint.channel; m->server_open = true;
    m->next = mailslots; mailslots = m; mailslot_count++;
    e = mailslot_install(p, d, a->mode, &a->fd);
    if (e) { d->object.release(&d->object); return e; }
    return 0;
}
static int mailslot_open(struct process *p, struct ciuki_mailslot_args *a)
{
    char name[CIUKI_MAILSLOT_NAME_MAX]; unsigned length;
    if (a->mode & ~CIUKI_MAILSLOT_CLOEXEC) return -EINVAL;
    int e = mailslot_read_name(a, name, &length);
    if (e) return e;
    struct mailslot *m = mailslot_lookup(name, length);
    if (!m) return -ENOENT;
    if (desktop_fd_slot(p, 0) < 0) return -EMFILE;
    struct desktop_description *d = 0;
    e = mailslot_end(p, m, 1, &d);
    if (e) return e;
    e = mailslot_install(p, d, a->mode, &a->fd);
    if (e) d->object.release(&d->object);
    return e;
}

/* A retained description for the length of one blocking call (the fd may be
 * closed meanwhile), as npipe_begin does. */
struct mailslot_op { struct channel_operation op; };
static void mailslot_cleanup(void *arg) { channel_cleanup(&((struct mailslot_op *)arg)->op); }
static struct mailslot_op *mailslot_begin(struct process *p, struct desktop_description *d)
{
    struct mailslot_op *o = kzalloc(sizeof(*o));
    if (!o) return 0;
    o->op.endpoint = d; o->op.process = p;
    d->object.retain(&d->object);
    struct proc_thread *t = proc_thread_for(g_current);
    if (t) { t->operation = &o->op; t->cleanup = mailslot_cleanup; }
    return o;
}
static int mailslot_end_op(struct mailslot_op *o, int rc)
{
    struct proc_thread *t = proc_thread_for(g_current);
    if (t) { t->operation = 0; t->cleanup = 0; }
    mailslot_cleanup(o);
    return rc;
}
struct mailslot_wait { struct mailslot_op *o; struct mailslot *m; uint32_t cancel; /* generation the read began on */ };
static bool mailslot_ready(void *ctx)
{
    struct mailslot_wait *w = ctx;
    return w->m->count || !w->m->server_open || channel_interrupted(w->o->op.process) ||
           w->m->cancel != w->cancel;
}
static bool mailslot_live(struct process *p, struct channel *c, unsigned side)
{ return security_process_live(p) && security_subject_matches(c->subjects[side], p); }

static int mailslot_read(struct process *p, struct desktop_description *d, struct ciuki_mailslot_args *a)
{
    struct mailslot *m = mailslot_of(d); struct channel *c = d->u.endpoint.channel;
    if (d->u.endpoint.side || (d->flags & O_ACCMODE) == O_WRONLY) return -EINVAL;   /* Wine: STATUS_INVALID_PARAMETER */
    if (a->bytes > CIUKI_IO_MAX) return -EINVAL;
    if (!mailslot_live(p, c, 0)) return -EACCES;
    struct mailslot_op *o = mailslot_begin(p, d);
    if (!o) return -ENOMEM;
    /* The destination is pinned (it may block) before the queue is looked at;
     * the checks and the copy then run with no yield in between. A message
     * never exceeds CIUKI_MAILSLOT_MESSAGE_MAX, so no more is pinned. */
    unsigned window = a->bytes < CIUKI_MAILSLOT_MESSAGE_MAX ? a->bytes : CIUKI_MAILSLOT_MESSAGE_MAX;
    if (window) {
        int e = ua_pin(p->memory, &o->op.pin, a->buffer, window, true);
        if (e) return mailslot_end_op(o, e);
        o->op.pinned = true;
    }
    uint32_t timeout = m->timeout;
    uint64_t deadline = timeout == CIUKI_MAILSLOT_WAIT_FOREVER ? UINT64_MAX : deadline_after_ms(timeout);
    struct mailslot_wait w = { o, m, m->cancel };   /* CANCEL ends every read that began before it */
    for (;;) {
        if (channel_interrupted(p)) return mailslot_end_op(o, -EINTR);
        if (m->cancel != w.cancel) return mailslot_end_op(o, -ECANCELED);
        if (m->count) {
            struct ms_message *msg = m->head;
            if (msg->bytes > window) { a->result = 0; a->next_size = msg->bytes; return mailslot_end_op(o, -EMSGSIZE); }
            unsigned done = 0;
            for (unsigned i = 0; i < msg->npages; i++) {
                unsigned n = msg->bytes - done < 4096u ? msg->bytes - done : 4096u;
                int e = copy_to_user(a->buffer + done, P2V(msg->pages[i]), n);
                if (e) return mailslot_end_op(o, e);
                done += n;
            }
            m->head = msg->next; if (!m->head) m->tail = 0;
            m->count--; m->pages -= msg->npages;
            a->result = msg->bytes;
            ms_message_free(msg);
            mailslot_changed(m, POLLOUT); /* space for the writers */
            return mailslot_end_op(o, 0);
        }
        if (!m->server_open) return mailslot_end_op(o, -EPIPE);
        if (a->mode & CIUKI_MAILSLOT_NOWAIT) return mailslot_end_op(o, -EAGAIN);
        if (!timeout || (deadline != UINT64_MAX && g_ticks >= deadline)) return mailslot_end_op(o, -ETIMEDOUT);
        kwait_wait_until(&m->waiters, mailslot_ready, &w, deadline);
    }
}
static int mailslot_write(struct process *p, struct desktop_description *d, struct ciuki_mailslot_args *a)
{
    struct mailslot *m = mailslot_of(d); struct channel *c = d->u.endpoint.channel;
    if (!d->u.endpoint.side || (d->flags & O_ACCMODE) == O_RDONLY) return -EINVAL;
    if (a->bytes > CIUKI_MAILSLOT_MESSAGE_MAX || (m->max_message && a->bytes > m->max_message)) return -EINVAL;
    if (!mailslot_live(p, c, 1)) return -EACCES;
    struct mailslot_op *o = mailslot_begin(p, d);
    if (!o) return -ENOMEM;
    if (a->bytes) {
        int e = ua_pin(p->memory, &o->op.pin, a->buffer, a->bytes, false);
        if (e) return mailslot_end_op(o, e);
        o->op.pinned = true;
    }
    /* From here to the queue insertion nothing yields. */
    if (!m->server_open) return mailslot_end_op(o, -ENOENT);
    unsigned pages = (a->bytes + 4095u) / 4096u;
    if (m->count >= CIUKI_MAILSLOT_QUEUE_MAX || m->pages + pages > CIUKI_MAILSLOT_PAGES_MAX)
        return mailslot_end_op(o, -ENOSPC);
    struct ms_message *msg = kzalloc(sizeof(*msg));
    if (!msg) return mailslot_end_op(o, -ENOMEM);
    for (; msg->npages < pages; msg->npages++) {
        uint32_t page = pmm_alloc();
        if (!page) { ms_message_free(msg); return mailslot_end_op(o, -ENOMEM); }
        msg->pages[msg->npages] = page; desktop_objects.pages++;
    }
    unsigned done = 0;
    for (unsigned i = 0; i < pages; i++) {
        unsigned n = a->bytes - done < 4096u ? a->bytes - done : 4096u;
        int e = copy_from_user(P2V(msg->pages[i]), a->buffer + done, n);
        if (e) { ms_message_free(msg); return mailslot_end_op(o, e); }
        done += n;
    }
    msg->bytes = a->bytes;
    if (m->tail) m->tail->next = msg; else m->head = msg;
    m->tail = msg; m->count++; m->pages += pages;
    a->result = a->bytes;
    mailslot_changed(m, POLLIN);      /* the reader's message */
    return mailslot_end_op(o, 0);
}
static int mailslot_info(struct desktop_description *d, struct ciuki_mailslot_args *a)
{
    struct mailslot *m = mailslot_of(d);
    if (d->u.endpoint.side) return -EINVAL;
    a->max_message = m->max_message; a->timeout = m->timeout;
    a->count = m->count; a->next_size = m->head ? m->head->bytes : CIUKI_MAILSLOT_NO_MESSAGE;
    a->cancel = m->cancel;
    return 0;
}

int mailslot_poll_events(struct desktop_description *d)
{
    struct mailslot *m = mailslot_of(d);
    if (!d->u.endpoint.side) return m->count ? POLLIN : 0;
    if (!m->server_open) return POLLERR | POLLHUP;
    return m->count < CIUKI_MAILSLOT_QUEUE_MAX && m->pages < CIUKI_MAILSLOT_PAGES_MAX ? POLLOUT : 0;
}
/* Plain read()/write() on a mailslot end: one message per call, the
 * mailslot's own timeout; returns -errno or the bytes moved. */
int mailslot_rw(struct process *p, struct desktop_description *d, uint32_t address, uint32_t bytes, bool write)
{
    struct ciuki_mailslot_args a = { .buffer = address, .bytes = bytes };
    int e = write ? mailslot_write(p, d, &a) : mailslot_read(p, d, &a);
    return e ? e : (int)a.result;
}

int mailslot_syscall(struct process *p, uint32_t address)
{
    struct ciuki_mailslot_args a;
    struct ua_pin pin;
    int e = ua_pin(p->memory, &pin, address, sizeof(a), true);
    if (e) return e;
    e = copy_from_user(&a, address, sizeof(a));
    if (!e && (a.version != CIUKI_MAILSLOT_VERSION || a.size != sizeof(a))) e = -EINVAL;
    if (e) { ua_unpin(p->memory, &pin); return e; }
    ua_unpin(p->memory, &pin);
    a.result = a.next_size = a.count = 0;
    struct desktop_description *d = 0;
    if (a.action != CIUKI_MAILSLOT_CREATE && a.action != CIUKI_MAILSLOT_OPEN) {
        d = desktop_fd(p, a.fd);
        if (!d || d->kind != DESKTOP_CHANNEL || !mailslot_of(d)) return -EBADF;
    }
    if (!security_process_live(p)) return -EACCES;
    switch (a.action) {
    case CIUKI_MAILSLOT_CREATE: e = mailslot_create(p, &a); break;
    case CIUKI_MAILSLOT_OPEN: e = mailslot_open(p, &a); break;
    case CIUKI_MAILSLOT_READ: e = mailslot_read(p, d, &a); break;
    case CIUKI_MAILSLOT_WRITE: e = mailslot_write(p, d, &a); break;
    case CIUKI_MAILSLOT_INFO: e = mailslot_info(d, &a); break;
    case CIUKI_MAILSLOT_SET_TIMEOUT:
        if (d->u.endpoint.side) e = -EINVAL;
        else { mailslot_of(d)->timeout = a.timeout; mailslot_changed(mailslot_of(d), 0); e = 0; }
        break;
    case CIUKI_MAILSLOT_CANCEL: {
        struct mailslot *m = mailslot_of(d);
        if (d->u.endpoint.side) { e = -EINVAL; break; }
        if (++m->cancel == 0) m->cancel = 1;
        a.cancel = m->cancel;
        mailslot_changed(m, 0);
        e = 0; break;
    }
    default: return -EINVAL;
    }
    int c = copy_to_user(address, &a, sizeof(a));
    if (c && !e && (a.action == CIUKI_MAILSLOT_CREATE || a.action == CIUKI_MAILSLOT_OPEN)) desktop_close(p, a.fd);
    return c ? c : e;
}
