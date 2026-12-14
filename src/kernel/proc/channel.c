/* Bounded duplex queues. Preparation, copyout and publication are separate:
 * bad buffers/full fd tables cannot consume a head message.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
extern uint32_t file_description_count(void) __attribute__((weak));
#define FILE_OBJECTS ((file_description_count ? file_description_count() : 0) + (net_socket_count ? net_socket_count() : 0))
extern uint32_t net_socket_count(void) __attribute__((weak));
struct process;
extern void net_fd_changed(struct process *, unsigned) __attribute__((weak));
extern void w32_changed_wake(void) __attribute__((weak));
/* fx-w32wake: proc/win32/service.c; harnesses without the Win32 personality */
extern void w32_endpoint_changed(void *watch, unsigned kind) __attribute__((weak));
#pragma weak w32_service_listen_ready /* fx-acceptwake: harnesses without the Win32 personality */
#include <ciuki/desktop.h>
#include <ciuki/signal.h>
#include <ciuki/security.h>
#include <ciuki/pollwait.h>
#include "../fs/owner_channel.h"
#pragma weak proc_notify /* sec-own: channel harnesses without the process table */

struct channel_message {
    bool reply; /* credit retired at enqueue, not again at receive */
    uint32_t queued_ms; /* fx-hungdump: g_ticks at enqueue (channel_process_backlog) */
    struct ciuki_message wire;
    struct desktop_description *attachments[CIUKI_MESSAGE_FD_MAX];
    struct channel_message *next;
};
struct channel_queue { struct channel_message *head, *tail; unsigned count; };
static struct channel *security_channels;
static uint32_t endpoint_high_water, service_exchanges;
struct npipe;
struct mailslot;
struct channel {
    uint8_t *pipe_buffer;
    struct npipe *npipe; /* fx-bc-ax8: a named pipe instance (channel_npipe.inc) */
    struct mailslot *mailslot; /* fx-gap61 w32r3: a mailslot end (channel_mailslot.inc) */
    unsigned pipe_head,pipe_bytes;uint32_t pipe_page;
    struct channel_queue inbox[2];
    struct kwait changed[2];
    struct kwait receive[2]; /* reply dependencies; send-space waits stay ownerless */
    uint32_t outbound[2]; /* ordinary send/read credits, never RPC correlation */
    bool reading[2];
    bool open[2];
    bool revoked[2], handed[2];
    uint32_t generation[2];
    struct security_subject *subjects[2];
    struct { uint32_t id, generation, slot; bool native; } receiver[2];
    struct channel *security_next;
    uint32_t service, service_generation;
    bool accepted, exchange, admitted, complete[2], replying;
    bool readiness, ready_sent;
    uint64_t request_id, last_request_id, deadline;
    uint32_t frame_header[16], reply_header[16], received[2];
    uint32_t body_pages[2][2], delivered[2];
    bool drained[2];
    /* fx-xf5 round 3: files the client handed for the server (call 101
     * CIUKI_SECURITY_SERVICE_FILE), retained until taken, replaced or the
     * link closes; their O_ACCMODE. */
    struct proc_object *files[CIUKI_SECURITY_FILE_SLOTS];
    uint32_t file_access[CIUKI_SECURITY_FILE_SLOTS];
    /* fx-w32wake: the Win32 service link whose waiters read this side's
     * readiness (channel_w32_watch); NULL on every other channel. */
    void *w32_watch[2];
    uint8_t w32_kind[2];
    /* fx-pollherd: the native poll entries of each side (ciuki/pollwait.h);
     * a named pipe's two ends use these too, a mailslot its own head. */
    struct poll_head poll[2];
};

static void channel_security_discard(struct channel *c);
static void channel_security_reclaim(struct channel *c);
static int channel_security_server_fd(const struct channel *, const struct process *);
static int channel_security_frame(struct channel *, unsigned, const struct ciuki_message *);
static void channel_security_timeout(struct channel *c);
static bool channel_security_readable(struct channel *c, unsigned side)
{ return c->exchange && c->complete[side^1] && !c->drained[side]; }
static void channel_security_message(struct channel *, unsigned, struct ciuki_message *);
static struct task *channel_receiver(struct channel *c, unsigned side)
{
    if (c->receiver[side].native) {
        struct proc_thread *thread = proc_thread_slot(c->receiver[side].slot);
        struct task *t = thread ? thread->task : 0;
        return t && t->id == c->receiver[side].id && t->generation == c->receiver[side].generation &&
            t->state != T_ZOMBIE && t->state != T_DEAD ? t : 0;
    }
    if (!c->receiver[side].id) return 0;
    for (struct task *t = sched_tasks(); t; t = t->all_next)
        if (t->id == c->receiver[side].id && t->generation == c->receiver[side].generation &&
            t->state != T_ZOMBIE && t->state != T_DEAD) return t;
    return 0;
}
/* Before the first receive (including SERVICE_ACCEPT), only an unambiguous
 * live peer task may stand in for the handler. Never pick an arbitrary thread
 * of a multithreaded process. Stored identities include the task generation. */
static struct task *channel_handler(struct channel *c, unsigned side)
{
    struct task *receiver = channel_receiver(c, side);
    if (receiver) return receiver;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *thread = proc_thread_slot(i);
        struct task *t = thread ? thread->task : 0;
        if (!t || t->state == T_ZOMBIE || t->state == T_DEAD ||
            thread->process->subject != c->subjects[side]) continue;
        if (receiver) return 0;
        receiver = t;
    }
    return receiver;
}
/* This side waits for an answer: a service client's exchange the server has
 * not completed, or an ordinary channel side with requests out and reading. */
static bool channel_request_outstanding(const struct channel *c, unsigned side)
{
    return c->service ? !side && c->exchange && !c->complete[1] : c->outbound[side] && c->reading[side];
}
static void channel_receive_owners(struct channel *c)
{
    uint32_t f = irq_save();
    for (unsigned side = 0; side < 2; side++) {
        bool request = channel_request_outstanding(c, side);
        struct task *owner = request && c->open[0] && c->open[1] &&
            !c->revoked[0] && !c->revoked[1] ? channel_handler(c, side ^ 1) : 0;
        if (c->receive[side].owner == owner) continue;
        if (ksync_depend_retarget)
            ksync_depend_retarget(c->receive[side].owner, owner, &c->receive[side]);
        kwait_set_owner(&c->receive[side], owner);
    }
    irq_restore(f);
}
static void channel_receiving(struct channel *c, unsigned side)
{
    uint32_t f = irq_save();
    c->receiver[side].id = g_current->id;
    c->receiver[side].generation = g_current->generation;
    struct proc_thread *thread = proc_thread_for(g_current);
    c->receiver[side].native = thread != 0;
    c->receiver[side].slot = thread ? thread->slot : 0;
    channel_receive_owners(c);
    irq_restore(f);
}
static void channel_reading_done(struct channel *c, unsigned side)
{
    if (c->service) return;
    uint32_t f = irq_save();
    struct kwait *q = &c->receive[side];
    bool reading = q->head != 0;
    /* One poll timeout must not revoke another client's persistent read.
     * Inspect only this owner's incoming donors, not the global task list. */
    for (struct kdonor *d = q->owner ? q->owner->donors : 0; d; d = d->next)
        if (d->task->depend_object == q) { reading = true; break; }
    c->reading[side] = reading;
    channel_receive_owners(c);
    irq_restore(f);
}
static void channel_sent(struct channel *c, unsigned side, bool reply, bool notify)
{
    /* Unmarked sends can be notifications, requests or duplex callbacks.
     * Only an actual read wait installs donation. An explicit ordinary RPC
     * reply ends one peer credit at enqueue and earns no reverse credit:
     * an idle server must not lend its priority to a CPU-bound client.
     * An explicit notification (fx-nsresponsive round 4) earns no credit
     * either: the desktop's poll after forwarding input or acknowledging a
     * frame does not wait for that client, and lent the compositor's level
     * to a CPU-bound browser (T23 da2b6d17: 1,897 inheritances, NetSurf's
     * below-normal background step lifted back to 9). Windows 98 has no
     * priority inheritance for posted messages or painting either.
     * Framed services already have their complete-reply boundary. */
    if (!c->service) {
        if (reply) {
            if (c->outbound[side^1]) c->outbound[side^1]--;
        } else if (!notify && c->outbound[side] != UINT32_MAX) c->outbound[side]++;
    }
    channel_receiving(c, side);
}
static void channel_wake(struct channel *c, unsigned side)
{
    /* Ordinary messages carry no reply/callback discriminator. Data becoming
     * readable satisfies the current read wait, without classifying the
     * message or consuming the sender's eligibility for its next read.
     * Withdraw before wake so a runnable client need not compete against
     * the priority it just lent its peer. */
    if (!c->service && c->inbox[side].head && c->reading[side]) {
        c->reading[side] = false;
        channel_receive_owners(c);
    }
    kwait_wake_all(&c->changed[side]);
    /* A partial service reply is not completion: keep its client's donation
     * in place until the last fragment, cancellation or peer loss. */
    if (!c->service || channel_security_readable(c, side) ||
        c->revoked[0] || c->revoked[1] || !c->open[side ^ 1])
        kwait_wake_all(&c->receive[side]);
}
/* fx-w32wake (docs/design/win32-personality-contract.md, amendment
 * fx-w32wake): the readiness of `side` changed (a message was queued for it,
 * its peer closed or an end was revoked). Only a side that Win32 waiters
 * read is watched: the ends of a Win32 service link (proc/win32/service.c).
 * Every other channel (native programs and the desktop, framed security
 * services, kernel notifications, pipes) runs no Win32 code here: its own
 * waiters sleep on c->changed/c->receive and on poll (channel_poll).
 * Before, every send and close in the system called w32_changed_wake(),
 * which made each Win32 service wait runnable (T23 boot 086: w32srv's 5 s
 * W32_SVC_WAIT with 0.5-2.5 s not blocked). The state is published before
 * this call, as for channel_wake. Thread context, no lock, no allocation. */
static void channel_w32_changed(struct channel *c, unsigned side)
{
    if (c->w32_watch[side] && w32_endpoint_changed) w32_endpoint_changed(c->w32_watch[side], c->w32_kind[side]);
}
/* The link sets its watch while it retains `end` and clears it (watch NULL)
 * before it drops that reference, so a watch never outlives its link. */
void channel_w32_watch(struct proc_object *end, void *watch, unsigned kind)
{
    if (!desktop_object_is_channel(end)) return;
    struct desktop_description *d = (struct desktop_description *)end;
    struct channel *c = d->u.endpoint.channel;
    if (!c || c->pipe_buffer || c->npipe || c->mailslot) return;
    uint32_t f = irq_save();
    c->w32_watch[d->u.endpoint.side] = watch;
    c->w32_kind[d->u.endpoint.side] = watch ? (uint8_t)kind : 0;
    irq_restore(f);
}
/* fx-pollherd (docs/design/win32-personality-contract.md, amendment
 * fx-pollherd; Linux v6.12 fs/select.c pollwake, fs/pipe.c): the native
 * pollers of `side` whose key meets `events` (0: every event, Linux's NULL
 * key) scan again, and nobody else. Before, every change here called
 * net_fd_changed(0, 0), which made every poll()/select() of the system and
 * every adapter wait of lwIP runnable. The state is published before this
 * call, as for channel_wake. Thread context; interrupts are disabled around
 * the walk (the entries are on poll callers' stacks). */
static void channel_poll(struct channel *c, unsigned side, uint32_t events)
{
    uint32_t f = irq_save();
    poll_wake(&c->poll[side], events);
    irq_restore(f);
}
/* Listening descriptors (DESKTOP_LISTEN): their readiness is a pending link
 * of the poller's own service (channel_listen_poll_events), published by
 * channel_service_offered. fx-pollherd round 2: one head per namespace and
 * service, as a Linux listening socket has its own queue, woken by its own
 * sk_data_ready when a connection reaches it (net/core/sock.c v6.12
 * sock_def_readable: wake_up_interruptible_sync_poll(&wq->wait, ...) on
 * that socket's sk_wq); round 1 had one head for every listener. Native services are
 * 1..CIUKI_SECURITY_SERVICE_DESKTOP, Win32 ones 1..2 (W32_SERVICE_*); index
 * 0 takes an out-of-range number, which no registered server can have. */
#define LISTEN_HEADS (CIUKI_SECURITY_SERVICE_DESKTOP + 1u)
static struct poll_head listen_poll[2][LISTEN_HEADS];
static struct poll_head *listen_head(bool w32, uint32_t service)
{
    return &listen_poll[w32 ? 1 : 0][service < LISTEN_HEADS ? service : 0];
}
static bool channel_ui_authority(struct process *p)
{
    for (unsigned i = 0; i < CIUKI_OPEN_MAX; i++) {
        struct desktop_description *d = desktop_fd(p, (int)i);
        if (d && d->kind == DESKTOP_INPUT && d->owner == p->pid) return true;
    }
    return false;
}
struct channel_operation {
    struct desktop_description *endpoint;
    struct channel_message *message;
    struct process *process;
    struct ua_pin pin;
    bool pinned;
    bool pending; /* on pending_sends (below) */
    struct channel_operation *pending_next;
};
/* fx-instexit round 3 (design review P2-1): the sends that have retained
 * their attachments and not yet queued them. A full queue blocks the sender
 * with the message in its operation only; until round 3 nothing but the
 * reference said that the attached pipe end was on its way, so another
 * thread's close of the sender's last descriptor revoked the side and the
 * send then delivered an end that answered EACCES. An operation is listed
 * from before its first attachment is retained until the message is queued
 * (the queue then holds the ends) or the send is cancelled (channel_cleanup:
 * the close that was held back takes effect then). */
static struct channel_operation *pending_sends;
static void channel_pending_remove(struct channel_operation *op)
{
    if (!op->pending) return;
    struct channel_operation **at = &pending_sends;
    while (*at && *at != op) at = &(*at)->pending_next;
    if (*at) *at = op->pending_next;
    op->pending = false; op->pending_next = 0;
}
static void channel_end_closed(struct process *p, struct desktop_description *d);

static void channel_message_free(struct channel_message *m)
{
    if (!m) return;
    for (unsigned i = 0; i < CIUKI_MESSAGE_FD_MAX; i++)
        if (m->attachments[i]) m->attachments[i]->object.release(&m->attachments[i]->object);
    kfree(m);
}

void npipe_release(struct desktop_description *d);
int npipe_rw(struct process *, struct desktop_description *, uint32_t, uint32_t, bool);
int npipe_poll_events(struct desktop_description *d);
void mailslot_release(struct desktop_description *d);
int mailslot_rw(struct process *, struct desktop_description *, uint32_t, uint32_t, bool);
int mailslot_poll_events(struct desktop_description *d);
struct poll_head *mailslot_poll_head(struct desktop_description *d);
/* f7-14: both processes hold opposite open ends of one channel. The
 * desktop's native clients are exactly its channel peers; the present lease
 * admits them beside the Win32 service links. */
bool channel_connected(const struct process *a, const struct process *b)
{
    if (!a || !b || a == b) return false;
    for (unsigned i = 0; i < CIUKI_OPEN_MAX; i++) {
        struct desktop_description *x = desktop_fd(a, (int32_t)i);
        if (!x || x->kind != DESKTOP_CHANNEL || channel_is_pipe(x)) continue;
        struct channel *c = x->u.endpoint.channel;
        if (!c->open[0] || !c->open[1]) continue;
        for (unsigned j = 0; j < CIUKI_OPEN_MAX; j++) {
            struct desktop_description *y = desktop_fd(b, (int32_t)j);
            if (y && y->kind == DESKTOP_CHANNEL && y->u.endpoint.channel == c &&
                y->u.endpoint.side != x->u.endpoint.side) return true;
        }
    }
    return false;
}
void channel_release(struct desktop_description *d)
{
    struct channel *c = d->u.endpoint.channel;
    if (!c) return;
    if (c->npipe) { npipe_release(d); return; }
    if (c->mailslot) { mailslot_release(d); return; }
    unsigned side = d->u.endpoint.side;
    /* fx-xf5 round 3: no end may take a handed file once either closes. A
     * final close of a file may yield (it takes the namespace lock); this
     * is a descriptor close's process context, as desktop_close's. */
    for (unsigned i = 0; i < CIUKI_SECURITY_FILE_SLOTS; i++) {
        struct proc_object *f = c->files[i];
        c->files[i] = 0; c->file_access[i] = 0;
        if (f) f->release(f);
    }
    /* Keep this side open while reclaim releases the unaccepted peer: its
     * final release must not free the channel underneath this release. */
    if (!side) channel_security_reclaim(c);
    uint32_t f = irq_save();
    struct task *receiver = channel_receiver(c, side);
    if (receiver && receiver->focused) task_focus(0);
    irq_restore(f);
    c->open[side] = false;
    channel_receive_owners(c);
    struct channel_message *m = c->inbox[side].head;
    while (m) {
        struct channel_message *next = m->next;
        channel_message_free(m);
        desktop_objects.messages--;
        m = next;
    }
    c->inbox[side] = (struct channel_queue){ 0 };
    channel_wake(c, 0);
    channel_wake(c, 1);
    /* fx-pollherd: the peer's hang-up (POLLHUP, POLLIN at end of file; a
     * pipe's write end POLLERR). Linux pipe_release wakes both queues with
     * no key. This side's description is being released: nobody polls it. */
    channel_poll(c, side ^ 1, 0);
    /* fx-w32wake: the hang-up. A service link retains both of its ends
     * while it watches them, so a watched channel is not released here
     * today; the calls keep the hang-up published if that ever changes. */
    channel_w32_changed(c, 0);
    channel_w32_changed(c, 1);
    if (c->service) channel_security_discard(c);
    if (!c->open[side ^ 1]) {
        struct channel **at=&security_channels;
        while (*at && *at!=c) at=&(*at)->security_next;
        if (*at) *at=c->security_next;
        desktop_objects.channels--;
        security_subject_put(c->subjects[0]);
        security_subject_put(c->subjects[1]);
        if(c->pipe_page){pmm_free(c->pipe_page);desktop_objects.pages--;}
        kfree(c);
    }
}

int channel_pair(struct process *p, int32_t fds[2])
{
    if (!security_process_live(p)) return -EACCES;
    if (endpoint_high_water==UINT32_MAX) return -EAGAIN;
    int a = desktop_fd_slot(p, 0);
    int b = a < 0 ? a : desktop_fd_slot(p, (unsigned)a + 1);
    if (b < 0) return -EMFILE;
    if (desktop_objects.descriptions + FILE_OBJECTS > CIUKI_OPEN_DESCRIPTION_MAX - 2) return -ENFILE;
    struct channel *c = kzalloc(sizeof(*c));
    if (!c) return -ENOMEM;
    struct desktop_description *ends[2] = { 0 };
    for (unsigned i = 0; i < 2; i++) {
        ends[i] = desktop_description_new(DESKTOP_CHANNEL, O_RDWR);
        if (!ends[i]) {
            if (ends[0]) ends[0]->object.release(&ends[0]->object);
            kfree(c);
            return -ENOMEM;
        }
    }
    int err = security_process_live(p) ? security_subject_get(p->subject) : -EACCES;
    if (!err) {
        err = security_subject_get(p->subject);
        if (err) security_subject_put(p->subject);
    }
    if (err) {
        ends[0]->object.release(&ends[0]->object);
        ends[1]->object.release(&ends[1]->object);
        kfree(c);
        return err;
    }
    if (endpoint_high_water==UINT32_MAX) {
        security_subject_put(p->subject); security_subject_put(p->subject);
        ends[0]->object.release(&ends[0]->object); ends[1]->object.release(&ends[1]->object);
        kfree(c); return -EAGAIN;
    }
    uint32_t generation=++endpoint_high_water;
    for (unsigned i = 0; i < 2; i++) {
        ends[i]->u.endpoint.channel = c;
        ends[i]->u.endpoint.side = i;
        c->open[i] = true;
        c->subjects[i] = p->subject;
        c->generation[i] = generation;
        kwait_init(&c->changed[i]);
        kwait_init(&c->receive[i]);
        c->receive[i].owner_preemptible = true;
    }
    c->security_next=security_channels; security_channels=c;
    desktop_objects.channels++;
    p->fds[a] = (struct proc_fd){ &ends[0]->object, FD_CLOEXEC };
    p->fds[b] = (struct proc_fd){ &ends[1]->object, FD_CLOEXEC };
    fds[0] = a; fds[1] = b;
    return 0;
}

static void channel_cleanup(void *arg)
{
    struct channel_operation *op = arg;
    if (op->pinned) ua_unpin(op->process->memory, &op->pin);
    if (op->pending) {
        /* fx-instexit round 3: a send given up before its message was queued
         * (signal, peer gone, bad attachment, the sender stopping). Its
         * attachments stop counting as held; an end the sender holds through
         * no descriptor any more is treated as closed by it now, exactly as
         * the close that found this send in progress would have treated it.
         * p->fds is absent when a discarded process's threads are released
         * after its descriptors (proc_discard). */
        struct process *p = op->process;
        channel_pending_remove(op);
        for (unsigned i = 0; op->message && i < CIUKI_MESSAGE_FD_MAX; i++) {
            struct desktop_description *d = op->message->attachments[i];
            if (!d || d->kind != DESKTOP_CHANNEL) continue;
            bool held = false;
            for (unsigned fd = 0; p->fds && fd < CIUKI_OPEN_MAX && !held; fd++)
                held = p->fds[fd].object == &d->object;
            if (!held) channel_end_closed(p, d);
        }
    }
    channel_message_free(op->message);
    op->endpoint->object.release(&op->endpoint->object);
    kfree(op);
}

static struct channel_operation *channel_begin(struct process *p, struct desktop_description *d)
{
    struct channel_operation *op = kzalloc(sizeof(*op));
    if (!op) return 0;
    op->endpoint = d;
    op->process = p;
    d->object.retain(&d->object);
    struct proc_thread *t = proc_thread_for(g_current);
    if (t) { t->operation = op; t->cleanup = channel_cleanup; }
    return op;
}

static int channel_end(struct channel_operation *op, int rc)
{
    struct proc_thread *t = proc_thread_for(g_current);
    if (t) { t->operation = 0; t->cleanup = 0; }
    channel_cleanup(op);
    return rc;
}

static bool channel_interrupted(struct process *p)
{
    struct proc_thread *t = proc_thread_for(g_current);
    return p->state == PROC_STOPPING || (t && proc_signal_caught(t));
}

static bool channel_send_ready(void *arg)
{
    struct channel_operation *op = arg;
    struct channel *c = op->endpoint->u.endpoint.channel;
    unsigned peer = op->endpoint->u.endpoint.side ^ 1;
    return c->revoked[0] || c->revoked[1] || !c->open[peer] || c->inbox[peer].count < CIUKI_CHANNEL_QUEUE_MAX ||
        channel_interrupted(op->process);
}
/* Pipes share descriptor ownership, inheritance, poll wakeups, security and
 * operation cancellation with channels. They never enter the message/RPC
 * protocol. Writes of at most 4096 bytes publish atomically; larger writes
 * may return a partial count. No pin/copy failure consumes buffered bytes. */
bool channel_is_pipe(const struct desktop_description *d)
{ return d&&d->kind==DESKTOP_CHANNEL&&d->u.endpoint.channel&&(d->u.endpoint.channel->pipe_buffer||d->u.endpoint.channel->npipe||d->u.endpoint.channel->mailslot); }
int channel_pipe_pair(struct process *p,int32_t fds[2])
{
    uint32_t page=pmm_alloc();if(!page)return -ENOMEM;
    int e=channel_pair(p,fds);if(e){pmm_free(page);return e;}
    struct desktop_description *r=desktop_fd(p,fds[0]),*w=desktop_fd(p,fds[1]);
    r->u.endpoint.channel->pipe_buffer=P2V(page);r->u.endpoint.channel->pipe_page=page;
    memset(P2V(page),0,4096);desktop_objects.pages++;r->flags=O_RDONLY;w->flags=O_WRONLY;
    p->fds[fds[0]].flags=p->fds[fds[1]].flags=0;
    return 0;
}
struct pipe_wait { struct channel_operation *op;unsigned bytes;bool write; };
static bool pipe_ready(void *ctx)
{
    struct pipe_wait *w=ctx;struct channel *c=w->op->endpoint->u.endpoint.channel;
    unsigned side=w->op->endpoint->u.endpoint.side;
    return c->revoked[0]||c->revoked[1]||!c->open[side^1]||channel_interrupted(w->op->process)||
        (w->write ? 4096-c->pipe_bytes>=w->bytes : c->pipe_bytes!=0);
}
int channel_pipe_rw(struct process *p,struct desktop_description *d,uint32_t address,uint32_t bytes,bool write)
{
    if(channel_is_pipe(d)&&d->u.endpoint.channel->npipe)return npipe_rw(p,d,address,bytes,write);
    if(channel_is_pipe(d)&&d->u.endpoint.channel->mailslot)return mailslot_rw(p,d,address,bytes,write);
    if(!channel_is_pipe(d)||d->u.endpoint.side!=(unsigned)write)return -EBADF;
    if(bytes>CIUKI_IO_MAX)return -EINVAL;
    struct channel *c=d->u.endpoint.channel;
    if(!security_process_live(p)||!security_subject_matches(c->subjects[d->u.endpoint.side],p))return -EACCES;
    if(!bytes)return 0;
    struct channel_operation *op=channel_begin(p,d);if(!op)return -ENOMEM;
    uint32_t n=bytes<4096?bytes:4096;
    int e=ua_pin(p->memory,&op->pin,address,n,!write);op->pinned=!e;
    if(e)return channel_end(op,e);
    struct pipe_wait wait={op,bytes<=4096?bytes:1,write};
    for(;;) {
        if(!security_process_live(p)||c->revoked[d->u.endpoint.side])return channel_end(op,-EACCES);
        if(channel_interrupted(p))return channel_end(op,-EINTR);
        if(write&&(!c->open[0]||c->revoked[0])) {
            struct proc_thread *t=proc_thread_for(g_current);if(t)proc_signal_pipe(t);
            return channel_end(op,-EPIPE);
        }
        unsigned available=write?4096-c->pipe_bytes:c->pipe_bytes;
        if(available && (!write||bytes>4096||available>=bytes)) {
            if(n>available)n=available;
            unsigned at=write?(c->pipe_head+c->pipe_bytes)%4096:c->pipe_head;
            unsigned first=n<4096-at?n:4096-at;
            /* Pinned copies cannot yield or fail after a partial publication. */
            e=write?copy_from_user(c->pipe_buffer+at,address,first):copy_to_user(address,c->pipe_buffer+at,first);
            if(!e&&first<n)e=write?copy_from_user(c->pipe_buffer,address+first,n-first):copy_to_user(address+first,c->pipe_buffer,n-first);
            if(e)return channel_end(op,e);
            bool was_empty=!c->pipe_bytes,was_full=c->pipe_bytes==4096;
            if(write)c->pipe_bytes+=n;
            else {c->pipe_head=(c->pipe_head+n)%4096;c->pipe_bytes-=n;}
            channel_wake(c,0);channel_wake(c,1);
            /* fx-pollherd, Linux fs/pipe.c: readers when it was empty
             * (EPOLLIN), writers when it was full (EPOLLOUT). */
            if(write&&was_empty)channel_poll(c,0,POLLIN);
            if(!write&&was_full)channel_poll(c,1,POLLOUT);
            return channel_end(op,(int)n);
        }
        if(!write&&(!c->open[1]||c->revoked[1]))return channel_end(op,0);
        if(d->flags&O_NONBLOCK)return channel_end(op,-EAGAIN);
        kwait_wait_until(&c->changed[d->u.endpoint.side],pipe_ready,&wait,UINT64_MAX);
    }
}

/* fx-bc-dospipe: a pipe transfer by kernel code acting for the pipe's
 * holder (the DOS VM's standard handles, dos_file_vm.c). Same buffer and
 * end-of-pipe rules as channel_pipe_rw, with a kernel buffer and no signal:
 * the wait is cut into 20 ms slices so that stop(arg) (the VM stopping) is
 * seen. Returns the bytes moved (at most bytes; a write may be partial), 0 at
 * the end of input or for a write without a reader (no SIGPIPE), -EINTR when
 * stopped, -EACCES when revoked, -EBADF for anything but the right end of an
 * anonymous pipe. */
/* fx-bc-dospipe: d is the read (write=false) or write end of an anonymous
 * pipe that p may use, the check channel_pipe_rw makes per transfer. */
bool channel_pipe_end(const struct desktop_description *d,bool write,const struct process *p)
{
    if(!channel_is_pipe(d)||d->u.endpoint.channel->npipe||d->u.endpoint.channel->mailslot||d->u.endpoint.side!=(unsigned)write)return false;
    const struct channel *c=d->u.endpoint.channel;
    return !c->revoked[d->u.endpoint.side]&&security_process_live(p)&&security_subject_matches(c->subjects[d->u.endpoint.side],p);
}
struct pipe_kernel_wait { struct channel *c; unsigned side; bool write; bool (*stop)(void *); void *arg; };
static bool pipe_kernel_ready(void *ctx)
{
    struct pipe_kernel_wait *w=ctx;struct channel *c=w->c;
    return c->revoked[0]||c->revoked[1]||!c->open[w->side^1]||(w->stop&&w->stop(w->arg))||
        (w->write ? c->pipe_bytes<4096 : c->pipe_bytes!=0);
}
int channel_pipe_kernel_rw(struct desktop_description *d,void *buffer,uint32_t bytes,bool write,bool (*stop)(void *),void *arg)
{
    if(!channel_is_pipe(d)||d->u.endpoint.channel->npipe||d->u.endpoint.channel->mailslot||d->u.endpoint.side!=(unsigned)write)return -EBADF;
    if(!bytes)return 0;
    struct channel *c=d->u.endpoint.channel;unsigned side=d->u.endpoint.side;
    struct pipe_kernel_wait wait={c,side,write,stop,arg};
    for(;;) {
        if(c->revoked[side])return -EACCES;
        if(stop&&stop(arg))return -EINTR;
        if(write&&(!c->open[0]||c->revoked[0]))return 0;
        unsigned available=write?4096-c->pipe_bytes:c->pipe_bytes;
        if(available) {
            unsigned n=bytes<available?bytes:available;
            unsigned at=write?(c->pipe_head+c->pipe_bytes)%4096:c->pipe_head;
            unsigned first=n<4096-at?n:4096-at;
            bool was_empty=!c->pipe_bytes,was_full=c->pipe_bytes==4096;
            if(write) {
                memcpy(c->pipe_buffer+at,buffer,first);
                if(first<n)memcpy(c->pipe_buffer,(const uint8_t *)buffer+first,n-first);
                c->pipe_bytes+=n;
            } else {
                memcpy(buffer,c->pipe_buffer+at,first);
                if(first<n)memcpy((uint8_t *)buffer+first,c->pipe_buffer,n-first);
                c->pipe_head=(c->pipe_head+n)%4096;c->pipe_bytes-=n;
            }
            channel_wake(c,0);channel_wake(c,1);
            if(write&&was_empty)channel_poll(c,0,POLLIN); /* fx-pollherd, as channel_pipe_rw */
            if(!write&&was_full)channel_poll(c,1,POLLOUT);
            return (int)n;
        }
        if(!write&&(!c->open[1]||c->revoked[1]))return 0;
        (void)kwait_wait_until(&c->changed[side],pipe_kernel_ready,&wait,deadline_after_ms(20));
    }
}

/* fx-instexit: an anonymous pipe end as a message attachment. Windows 98
 * hands a Win32 parent's redirected standard handles to the MS-DOS program
 * it starts (Microsoft KB Q150956: the child and its batch files inherit the
 * redirected handles of the console they share); here the DOS window is
 * started by the session desktop, so the ends travel from the requester
 * (the DOS agent of a Win32 caller, the Terminal's DOS_PIPE) to the desktop
 * in the request and reach the DOS Box by ordinary inheritance. acc-installers
 * 59d52159: the agent's request was refused with EBADF (attachments carried
 * surfaces only) and it ended with 255 before the desktop saw DOS_RUN.
 * The rule keeps user-security-kernel.md's attachment row ("Rights may only
 * be reduced. Cross-session/credential descriptor transfer is refused"): only
 * an end of an anonymous pipe (never a named pipe, a mailslot or a message
 * endpoint) that the sender may use itself, and only towards an endpoint
 * bound to the same credential as the end, which is what every later
 * channel_pipe_rw of the receiver requires anyway. The open description
 * itself travels (same end, same access); it arrives close-on-exec like a
 * surface. -EBADF: not such an end; -EACCES: the sender may not use it;
 * -EPERM: the receiving endpoint has another credential. */
static int pipe_attachment(struct process *p, const struct channel *link, unsigned peer, int32_t fd,
                           struct desktop_description **out)
{
    struct desktop_description *x = desktop_fd(p, fd);
    if (!x || !channel_is_pipe(x) || x->u.endpoint.channel->npipe || x->u.endpoint.channel->mailslot) return -EBADF;
    const struct channel *c = x->u.endpoint.channel;
    unsigned side = x->u.endpoint.side;
    if (c->revoked[side] || !security_subject_matches(c->subjects[side], p)) return -EACCES;
    const struct ciuki_credential *end = security_subject_credential(c->subjects[side]),
                                  *to = security_subject_credential(link->subjects[peer]);
    if (!end || !to || memcmp(end, to, sizeof(*end))) return -EPERM;
    x->object.retain(&x->object);
    *out = x;
    return 0;
}
int channel_send(struct process *p, int32_t fd, uint32_t message, uint32_t flags)
{
    struct desktop_description *d = desktop_fd(p, fd);
    if (!d || d->kind != DESKTOP_CHANNEL || channel_is_pipe(d)) return -EBADF;
    if (!security_process_live(p) || !security_subject_matches(d->u.endpoint.channel->subjects[d->u.endpoint.side], p)) return -EACCES;
    if (flags & ~(DONTWAIT | CIUKI_CHANNEL_FOCUS | CIUKI_CHANNEL_UNFOCUS | CIUKI_CHANNEL_INPUT | CIUKI_CHANNEL_REPLY |
                  CIUKI_CHANNEL_NOTIFY)) return -EINVAL;
    unsigned hints = flags & ~(DONTWAIT | CIUKI_CHANNEL_REPLY | CIUKI_CHANNEL_NOTIFY);
    bool reply = (flags & CIUKI_CHANNEL_REPLY) != 0, notify = (flags & CIUKI_CHANNEL_NOTIFY) != 0;
    if (reply && notify) return -EINVAL;
    if ((hints & CIUKI_CHANNEL_FOCUS) && (hints & CIUKI_CHANNEL_UNFOCUS)) return -EINVAL;
    if (hints && !channel_ui_authority(p)) return -EPERM;
    struct channel_operation *op = channel_begin(p, d);
    if (!op) return -ENOMEM;
    op->message = kzalloc(sizeof(*op->message));
    if (!op->message) return channel_end(op, -ENOMEM);
    op->message->reply=reply;
    struct ciuki_message *w = &op->message->wire;
    int err = copy_from_user(w, message, sizeof(*w));
    if (err) return channel_end(op, err);
    if (w->length > CIUKI_MESSAGE_PAYLOAD_MAX || w->fd_count > CIUKI_MESSAGE_FD_MAX)
        return channel_end(op, -EMSGSIZE);
    if (w->sender_pid || w->sender_tid) return channel_end(op, -EINVAL);
    if (d->u.endpoint.channel->service && (w->fd_count || hints || reply || notify)) return channel_end(op,-EPERM);
    if (d->u.endpoint.channel->readiness && (d->u.endpoint.side!=1 || w->fd_count || hints || reply || notify))
        return channel_end(op,-EPERM);
    for (unsigned i = w->length; i < sizeof(w->data); i++)
        if (w->data[i]) return channel_end(op, -EINVAL);
    for (unsigned i = w->fd_count; i < CIUKI_MESSAGE_FD_MAX; i++)
        if (w->fds[i]) return channel_end(op, -EINVAL);
    /* fx-instexit round 3: listed before the first end is retained (an
     * allocation below may reach a voluntary point). */
    if (w->fd_count) { op->pending = true; op->pending_next = pending_sends; pending_sends = op; }
    for (unsigned i = 0; i < w->fd_count; i++) {
        err = surface_attachment(p, w->fds[i], &op->message->attachments[i]);
        /* Not a surface: an anonymous pipe end may travel too (above). */
        if (err == -EBADF)
            err = pipe_attachment(p, d->u.endpoint.channel, d->u.endpoint.side ^ 1, w->fds[i], &op->message->attachments[i]);
        if (err) return channel_end(op, err);
        w->fds[i] = 0;
    }
    w->sender_pid = p->pid;
    struct proc_thread *sender=proc_thread_for(g_current);
    w->sender_tid=sender && sender->process==p ? sender->tid : 0;
    struct channel *c = d->u.endpoint.channel;
    unsigned peer = d->u.endpoint.side ^ 1;
    /* fx-hungdump: the start of the last request this task sent (never a
     * reply or a notification), for the task dump's request line. */
    if (!reply && !notify) {
        g_current->req_peer = security_subject_pid(c->subjects[peer]);
        g_current->req_length = w->length;
        memcpy(g_current->req_words, w->data, sizeof(g_current->req_words));
        g_current->req_tick = g_ticks ? g_ticks : 1;
    }
    for (;;) {
        if (!security_process_live(p)) return channel_end(op, -EACCES);
        channel_security_timeout(c);
        if (c->revoked[d->u.endpoint.side] || (c->service && c->revoked[peer])) return channel_end(op,-ESRCH);
        if (p->state == PROC_STOPPING) return channel_end(op, -EINTR);
        if (!c->open[peer] || c->revoked[peer]) {
            struct proc_thread *t = proc_thread_for(g_current);
            if (t) proc_signal_pipe(t);
            return channel_end(op, -EPIPE);
        }
        struct channel_queue *q = &c->inbox[peer];
        if (c->readiness && c->ready_sent) return channel_end(op,-EINVAL);
        if (c->service) {
            err=channel_security_frame(c,d->u.endpoint.side,w);
            if (!err) {
                channel_wake(c, peer);
                /* fx-pollherd: a complete frame makes the peer readable
                 * (channel_security_readable); a fragment does not, and a
                 * spurious scan of the peer's poll is the only cost. */
                channel_poll(c, peer, POLLIN);
                channel_w32_changed(c, peer); /* fx-w32wake: a framed service is never watched */
                /* sec-own: PID 1 serves OWNER in its maintenance turn; wake
                 * it for a complete request instead of the 100-tick poll. */
                if (c->service==CIUKI_SECURITY_SERVICE_OWNER && !d->u.endpoint.side && c->complete[0] && proc_notify) proc_notify();
            }
            return channel_end(op,err);
        }
        if (q->count < CIUKI_CHANNEL_QUEUE_MAX) {
            op->message->queued_ms = (uint32_t)g_ticks; /* fx-hungdump */
            if (q->tail) q->tail->next = op->message;
            else q->head = op->message;
            q->tail = op->message;
            q->count++;
            channel_pending_remove(op); /* fx-instexit round 3: the queue holds the attachments now */
            if (c->readiness) c->ready_sent=true;
            desktop_objects.messages++;
            /* The successful enqueue is delivery; failed/full queues and
             * polling never grant a boost. Identify the endpoint's UI thread,
             * not an arbitrary first thread in its process. */
            uint32_t f = irq_save();
            channel_sent(c, d->u.endpoint.side, reply, notify);
            struct task *receiver = channel_receiver(c, peer);
            if (receiver && (hints & CIUKI_CHANNEL_FOCUS)) task_focus(receiver);
            if (receiver && (hints & CIUKI_CHANNEL_UNFOCUS) && receiver->focused) task_focus(g_current);
            if (hints & CIUKI_CHANNEL_INPUT) task_input_delivered(receiver);
            irq_restore(f);
            channel_wake(c, peer);
            /* fx-pollherd: the peer's POLLIN, when its inbox was empty (a
             * poller of a non-empty inbox is not asleep: it was ready). */
            if (q->count == 1) channel_poll(c, peer, POLLIN);
            channel_w32_changed(c, peer); /* fx-w32wake: only the waiters of this end */
            op->message = 0;
            return channel_end(op, 0);
        }
        if ((flags & DONTWAIT) || (d->flags & O_NONBLOCK)) return channel_end(op, -EAGAIN);
        if (channel_interrupted(p)) return channel_end(op, -EINTR);
        g_current->wait_note = HT_NOTE_CHANNEL_SEND; /* fx-hungdump: the peer's full queue */
        g_current->wait_peer = security_subject_pid(c->subjects[peer]);
        g_current->wait_request = false;
        kwait_wait_until(&c->changed[peer], channel_send_ready, op, UINT64_MAX);
    }
}

struct channel_receive_operation {
    struct desktop_description *endpoint;
    struct process *process;
    struct ua_pin *pin;
};
static void channel_receive_cleanup(void *arg)
{
    struct channel_receive_operation *op = arg;
    ua_unpin(op->process->memory, op->pin);
    op->endpoint->object.release(&op->endpoint->object);
}

static bool channel_receive_ready(void *arg)
{
    struct channel_receive_operation *op = arg;
    struct channel *c = op->endpoint->u.endpoint.channel;
    unsigned side = op->endpoint->u.endpoint.side;
    channel_security_timeout(c);
    return (c->service ? channel_security_readable(c,side) : c->inbox[side].head!=0) ||
        c->revoked[0] || c->revoked[1] || !c->open[side ^ 1] || channel_interrupted(op->process);
}

int channel_recv(struct process *p, int32_t fd, uint32_t message, uint32_t flags)
{
    struct desktop_description *d = desktop_fd(p, fd);
    if (!d || d->kind != DESKTOP_CHANNEL || channel_is_pipe(d)) return -EBADF;
    if (!security_process_live(p) || !security_subject_matches(d->u.endpoint.channel->subjects[d->u.endpoint.side], p)) return -EACCES;
    if (flags & ~DONTWAIT) return -EINVAL;
    /* The syscall contract has no ENOMEM result for receive. A small
     * operation lives on the retained kernel stack, without allocation. */
    struct ua_pin pin;
    /* fx-kfix-r7 (the class of review P1-3): ua_pin can block; another
     * thread's close must not free the borrowed description meanwhile, so
     * it is retained first and the endpoint is checked again after. */
    d->object.retain(&d->object);
    int err = ua_pin(p->memory, &pin, message, sizeof(struct ciuki_message), true);
    if (err) { d->object.release(&d->object); return err; }
    if (!security_process_live(p) || !security_subject_matches(d->u.endpoint.channel->subjects[d->u.endpoint.side], p)) {
        ua_unpin(p->memory, &pin); d->object.release(&d->object); return -EACCES;
    }
    struct channel_receive_operation op = { .endpoint = d, .process = p, .pin = &pin };
    /* See stack cleanup below: a killed thread's stack remains until the
     * process collector invokes cleanup, before cancelling user pins. */
    struct proc_thread *t = proc_thread_for(g_current);
    if (t) { t->operation = &op; t->cleanup = channel_receive_cleanup; }
    struct channel *c = d->u.endpoint.channel;
    unsigned side = d->u.endpoint.side;
    /* An idle poller must not replace the thread that already dequeued this
     * request. Bind a different handler only when it actually receives data. */
    bool handling = c->service ? side == 1 && c->exchange && c->admitted : c->reading[side ^ 1];
    if (!handling) channel_receiving(c, side);
    else channel_receive_owners(c);
    for (;;) {
        if (!security_process_live(p)) { err = -EACCES; break; }
        channel_security_timeout(c);
        if (c->revoked[side] || (c->service && c->revoked[side^1])) { err=-ESRCH; break; }
        if (p->state == PROC_STOPPING) { err = -EINTR; break; }
        if (c->service && side==1 && !c->accepted) { err=-EAGAIN; break; }
        if (c->service && channel_security_readable(c,side)) {
            struct ciuki_message out;
            channel_security_message(c,side,&out);
            err=copy_to_user(message,&out,sizeof(out));
            if (!err) {
                if (side==1) channel_receiving(c,side);
                /* Pinned copy cannot yield: first server copy and CANCEL
                 * serialize at this transport admission boundary. */
                if (side==1) c->admitted=true;
                c->delivered[side]+=out.length-64;
                c->drained[side]=c->delivered[side]==c->received[side^1];
                if (side==1 && c->drained[side]) for (unsigned page=0;page<2;page++) {
                    if (c->body_pages[0][page]) pmm_free(c->body_pages[0][page]);
                    c->body_pages[0][page]=0;
                }
                if (side==0 && c->drained[side]) channel_security_discard(c);
                channel_wake(c, side);
                /* fx-pollherd: reading a fragment makes nothing readable or
                 * writable for anyone (a service link does not queue in the
                 * inbox, so its POLLOUT does not move): no poll wake. */
                err=1;
            }
            break;
        }
        struct channel_queue *q = &c->inbox[side];
        struct channel_message *m = (!c->service || c->complete[side^1]) ? q->head : 0;
        if (m) {
            struct ciuki_message out = m->wire;
            unsigned next = 0;
            err = 1;
            for (unsigned i = 0; i < out.fd_count; i++) {
                int slot = desktop_fd_slot(p, next);
                if (slot < 0) { err = -EMFILE; break; }
                out.fds[i] = slot;
                next = (unsigned)slot + 1;
            }
            if (err > 0) {
                err = copy_to_user(message, &out, sizeof(out));
                if (!err) {
                    channel_receiving(c,side);
                    for (unsigned i = 0; i < out.fd_count; i++) {
                        /* fx-picfreeze round 2: the numbers were chosen free before the
                         * (pinned, non-yielding) copy; an install that would replace a
                         * desktop slot is recorded (grants.c fd_release_note). */
                        bool over = p->fds[out.fds[i]].object != 0;
                        if (over && fd_release_note)
                            fd_release_note(p, out.fds[i], 0, FD_NOTE_INSTALL_OVER, (uintptr_t)__builtin_return_address(0));
                        p->fds[out.fds[i]] = (struct proc_fd){ &m->attachments[i]->object, FD_CLOEXEC };
                        /* fx-pollherd: a poll of the replaced descriptor reports
                         * POLLNVAL; the global wake that used to follow is gone. */
                        if (over && net_fd_changed) net_fd_changed(p, (unsigned)out.fds[i]);
                        m->attachments[i] = 0;
                    }
                    q->head = m->next;
                    if (!q->head) q->tail = 0;
                    q->count--; desktop_objects.messages--;
                    if (!c->service && !m->reply) {
                        if (c->outbound[side]) c->outbound[side]--;
                    }
                    if (c->service && side==1) c->admitted=true;
                    if (c->service && side==0 && !q->count) channel_security_discard(c);
                    channel_wake(c, side);
                    /* fx-pollherd: the peer's POLLOUT, when this inbox was full
                     * (Linux pipe_read wakes writers only if it was full). */
                    if (q->count + 1 == CIUKI_CHANNEL_QUEUE_MAX) channel_poll(c, side ^ 1, POLLOUT);
                    channel_message_free(m);
                    err = 1;
                }
            }
            break;
        }
        /* Ordinary channels retain their byte/message drain-to-EOF contract.
         * Authentication leases are already revoked; service channels above
         * discard unadmitted work/replies and never drain after revocation. */
        if (!c->open[side ^ 1] || c->revoked[side^1]) { err = 0; break; }
        c->reading[side] = true;
        channel_receive_owners(c);
        if ((flags & DONTWAIT) || (d->flags & O_NONBLOCK)) { err = -EAGAIN; break; }
        if (channel_interrupted(p)) { err = -EINTR; break; }
        /* fx-hungdump: a receive is a dependent wait when this side has a
         * request outstanding (the same rule that gives the queue an owner). */
        g_current->wait_note = HT_NOTE_CHANNEL_RECV;
        g_current->wait_peer = security_subject_pid(c->subjects[side ^ 1]);
        g_current->wait_request = channel_request_outstanding(c, side);
        kwait_wait_until(&c->receive[side], channel_receive_ready, &op, UINT64_MAX);
    }
    /* libreg's deadline-aware transport polls with DONTWAIT and sleeps
     * between attempts. As with VFS reservation polling, its dependency must
     * survive those sleeps. Reply completion revokes it by queue identity. */
    if (ksync_depend) {
        if (err == -EAGAIN && c->receive[side].owner)
            ksync_depend(c->receive[side].owner, &c->receive[side], KSYNC_DEPEND_CHANNEL);
        else if (g_current->depend_object == &c->receive[side]) ksync_depend(0, 0, 0);
    }
    if (!c->service && err != -EAGAIN) {
        channel_reading_done(c, side);
    }
    if (t) { t->operation = 0; t->cleanup = 0; }
    channel_receive_cleanup(&op);
    return err;
}

/* Internal service connection: reuse duplex queues and description limits;
 * move the peer into the server without exposing a cross-process F2 syscall. */
/* fx-sshcmd: bridge admits the console bridge (SERVICE_DESKTOP) between a
 * REMOTE-session member and the console desktop of the same user, whose
 * credentials differ (session, groups, interactive flag); the caller has
 * checked security_service_allowed and the server's identity. */
static int channel_connect_as(struct process *client, struct process *server, int32_t fds[2], bool bridge)
{
    if (!security_process_live(client) || !security_process_live(server)) return -EACCES;
    if (!security_same(client, server) && !security_system(client) && !security_system(server) &&
        !(bridge && security_credential(client)->uid == security_credential(server)->uid)) return -EACCES;
    int slot=desktop_fd_slot(server,0);
    if(slot<0)return -EMFILE;
    int err=channel_pair(client,fds);if(err)return err;
    /* channel_pair allocates and can reach a voluntary point. Recheck the
     * destination and both lifetimes before publishing the transferred end. */
    slot=desktop_fd_slot(server,0);
    if(slot<0 || client->state==PROC_STOPPING || server->state!=PROC_LIVE ||
       !security_process_live(client) || !security_process_live(server)){
        desktop_close(client,fds[0]);desktop_close(client,fds[1]);return slot<0?-EMFILE:-EINTR;
    }
    struct desktop_description *end = desktop_fd(client, fds[1]);
    struct channel *c = end->u.endpoint.channel;
    if ((err = security_subject_get(server->subject))) {
        desktop_close(client, fds[0]); desktop_close(client, fds[1]); return err;
    }
    security_subject_put(c->subjects[1]);
    c->subjects[1] = server->subject;
    c->handed[1] = true;
    server->fds[slot]=client->fds[fds[1]];
    client->fds[fds[1]]=(struct proc_fd){0};
    fds[1]=slot;return 0;
}
int channel_connect(struct process *client, struct process *server, int32_t fds[2])
{ return channel_connect_as(client, server, fds, false); }

int channel_peer_get(struct process *p, int32_t fd, struct security_peer *out)
{
    struct desktop_description *d = desktop_fd(p, fd);
    if (!d || d->kind != DESKTOP_CHANNEL) return -EBADF;
    struct channel *c = d->u.endpoint.channel;
    unsigned side = d->u.endpoint.side, peer = side ^ 1;
    if (!security_process_live(p) || !security_subject_matches(c->subjects[side], p)) return -EACCES;
    if (!c->open[peer] || c->revoked[side] || c->revoked[peer] || !security_subject_live(c->subjects[peer])) return -ESRCH;
    int err = security_subject_get(c->subjects[peer]);
    if (err) return err;
    d->object.retain(&d->object);
    *out = (struct security_peer){ &d->object, c->subjects[peer], c->generation[peer] };
    return 0;
}
bool channel_peer_live(const struct security_peer *p)
{
    if (!p || !p->endpoint || !p->subject) return false;
    const struct desktop_description *d = (const struct desktop_description *)p->endpoint;
    struct channel *c = d->u.endpoint.channel;
    unsigned side = d->u.endpoint.side, peer = side ^ 1;
    return c->open[peer] && !c->revoked[side] && !c->revoked[peer] &&
        c->generation[peer] == p->generation && c->subjects[peer] == p->subject && security_subject_live(p->subject);
}
void channel_peer_put(struct security_peer *p)
{
    if (!p) return;
    security_subject_put(p->subject);
    if (p->endpoint) p->endpoint->release(p->endpoint);
    *p = (struct security_peer){0};
}
/* sec-wire (QEMU run of image ae977fbe: "Files: desktop connection failed:
 * No such process"): the desktop launches a program as POSIX does, a pair,
 * a spawn that maps the client end to the child's fd 3, then close() of
 * its own copy (apps/desktop/desktop.c launch_program). POSIX close(2)
 * releases only that descriptor; the open description lives until the
 * last descriptor referring to it is closed. An ordinary endpoint reaches
 * another process only through same-credential inheritance (proc_inherit
 * requires security_same, channel_process_prepare checks the bound
 * credential; attachments carry surfaces and, since fx-instexit, ends of
 * anonymous pipes towards the same credential), and inheritance keeps the
 * established peer (user-security-kernel.md: "Dup/inheritance do not change
 * its peer"). So the bound subject's close does not revoke an ordinary side
 * while a live process with that credential still holds it; the side then
 * closes at the final release (channel_release) or with the subject's exit
 * (channel_security_revoke; fx-instexit round 3: an anonymous pipe side that
 * is still held outlives that exit too). Service links keep revocation at
 * close. */
/* Weak: channel host harnesses without the process table keep the plain rule. */
#pragma weak proc_reserved_at_slot
/* An end is held for a process that may use it, apart from the descriptors
 * of EXCEPT (the process closing or ending): the one question of the close
 * rule above and of the exit rule (channel_security_revoke). The close rule
 * asks for the description D that was closed, as it always did (a named pipe
 * instance can have a disconnected client's description on the same side);
 * the exit rule has no description and asks for side END_SIDE of END, which
 * for an anonymous pipe is one description (channel_pipe_pair).
 * Three holders count, each of the side's bound credential:
 * - a descriptor of another live process (inheritance, a received end);
 * - fx-instexit: an end queued as a message attachment on an endpoint that
 *   can still receive it. pipe_attachment admitted it only towards an endpoint
 *   bound to the end's credential; an endpoint that is closed, revoked or
 *   bound to a subject that is no longer live (ended, or its session closing)
 *   delivers nothing, and its queued messages go with it;
 * - fx-instexit round 3 (design review P2-1): an end retained by a send that
 *   is still waiting for queue space (pending_sends), while its sender is
 *   live: a stopping sender's send ends without delivering.
 * Message endpoints are never attachments, so only the first applies to them. */
static bool channel_end_is(const struct desktop_description *x, const struct desktop_description *d,
                           const struct channel *end, unsigned end_side)
{
    if (d) return x == d;
    return x && x->kind == DESKTOP_CHANNEL && x->u.endpoint.channel == end && x->u.endpoint.side == end_side;
}
static bool channel_end_held(const struct process *except, const struct desktop_description *d,
                             const struct channel *end, unsigned end_side)
{
    const struct security_subject *bound = end->subjects[end_side];
    for (const struct channel *c = security_channels; c; c = c->security_next)
        for (unsigned side = 0; side < 2; side++) {
            if (!c->open[side] || c->revoked[side] || !security_subject_live(c->subjects[side])) continue;
            for (const struct channel_message *m = c->inbox[side].head; m; m = m->next)
                for (unsigned i = 0; i < CIUKI_MESSAGE_FD_MAX; i++)
                    if (channel_end_is(m->attachments[i], d, end, end_side)) return true;
        }
    for (const struct channel_operation *op = pending_sends; op; op = op->pending_next) {
        if (!op->message || op->process->state == PROC_STOPPING || !security_process_live(op->process)) continue;
        for (unsigned i = 0; i < CIUKI_MESSAGE_FD_MAX; i++)
            if (channel_end_is(op->message->attachments[i], d, end, end_side)) return true;
    }
    if (!proc_reserved_at_slot) return false;
    for (unsigned slot = 0; slot < CIUKI_PROCESS_MAX; slot++) {
        const struct process *q = proc_reserved_at_slot(slot);
        if (!q || q == except || !q->fds || !security_process_live(q) || !security_subject_matches(bound, q)) continue;
        for (unsigned fd = 0; fd < CIUKI_OPEN_MAX; fd++)
            if (channel_end_is(desktop_fd(q, (int32_t)fd), d, end, end_side)) return true;
    }
    return false;
}
static bool channel_endpoint_inherited(const struct process *closing, const struct desktop_description *d)
{
    if (d->references <= 1) return false; /* only the closing descriptor remains */
    return channel_end_held(closing, d, d->u.endpoint.channel, d->u.endpoint.side);
}
/* The close rule for an end P has just stopped holding: its last descriptor
 * (channel_fd_closed) or, with no descriptor left, the attachment of a send
 * it gave up (channel_cleanup). */
static void channel_end_closed(struct process *p, struct desktop_description *d)
{
    struct channel *c = d->u.endpoint.channel;
    unsigned side = d->u.endpoint.side;
    if (c->subjects[side] == p->subject && (c->service || !channel_endpoint_inherited(p, d))) {
        c->revoked[side] = true;
        if (c->service) channel_security_discard(c);
        channel_receive_owners(c);
        channel_wake(c, 0); channel_wake(c, 1);
        /* fx-w32wake: a revoked end is the peer's hang-up (channel_poll_events
         * POLLHUP). No Win32 wake was published here before: the server's
         * service wait saw it at the next send anywhere in the system. */
        channel_w32_changed(c, 0); channel_w32_changed(c, 1);
        /* fx-pollherd: the same for native polls. Before, the close's
         * net_fd_changed(p, fd) woke every poller of the system; now it
         * wakes only p's, and the peer is told here. */
        channel_poll(c, 0, 0); channel_poll(c, 1, 0);
        channel_security_reclaim(c);
    }
}
void channel_fd_closed(struct process *p, struct proc_object *object)
{
    /* Called after detaching the slot. A duplicate still owns the endpoint. */
    for (unsigned i = 0; i < CIUKI_OPEN_MAX; i++)
        if (p->fds[i].object == object) return;
    /* Object may be a file/socket; never inspect a foreign object layout. */
    if (!desktop_object_is_channel(object)) return;
    channel_end_closed(p, (struct desktop_description *)object);
}
/* Inheritance preserves the established peer and generation. Only an explicit
 * controller handoff may replace an initially unbound endpoint identity. */
int channel_process_prepare(struct process *child)
{
    for (unsigned fd = 0; fd < CIUKI_OPEN_MAX; fd++) {
        struct desktop_description *d = desktop_fd(child, (int32_t)fd);
        if (!d || d->kind != DESKTOP_CHANNEL) continue;
        struct channel *c = d->u.endpoint.channel;
        unsigned side = d->u.endpoint.side;
        if (!security_subject_matches(c->subjects[side], child) || c->revoked[side]) return -EACCES;
    }
    return 0;
}
void channel_process_publish(struct process *child) { (void)child; }
void channel_process_abort(struct process *child) { (void)child; }

/* fx-q3ping, diagnostic only: the PID holding the other end of a channel
 * descriptor, or 0. Read at the start of a Win32 thread's IPCReceive/IPCSend
 * so its [win32] activity and syscall-slow records name the peer it waited
 * on (acc-quake3 63fa5d2f could not tell the registry from w32srv). */
uint32_t channel_peer_pid(struct process *p, int32_t fd)
{
    struct desktop_description *d = p ? desktop_fd(p, fd) : 0;
    if (!d || d->kind != DESKTOP_CHANNEL) return 0;
    return security_subject_pid(d->u.endpoint.channel->subjects[d->u.endpoint.side ^ 1]);
}
/* fx-hungdump (ciuki/hungtask.h): messages waiting unread on p's ordinary
 * channel endpoints and the age of the oldest; the hung-task scan's view of
 * a desktop's pending client work. Read-only walk with no scheduling point
 * (the caller does not yield between it and its use). */
unsigned channel_process_backlog(const struct process *p, uint64_t now, uint64_t *oldest_ms)
{
    unsigned count = 0;
    uint32_t oldest = 0;
    bool any = false;
    if (oldest_ms) *oldest_ms = 0;
    if (!p || !p->fds) return 0;
    for (int fd = 0; fd < CIUKI_OPEN_MAX; fd++) {
        struct desktop_description *d = desktop_fd(p, fd);
        if (!d || d->kind != DESKTOP_CHANNEL || channel_is_pipe(d)) continue;
        const struct channel *c = d->u.endpoint.channel;
        if (!c || c->service) continue;
        const struct channel_queue *q = &c->inbox[d->u.endpoint.side];
        if (!q->head) continue;
        count += q->count;
        uint32_t age = (uint32_t)now - q->head->queued_ms;
        if (!any || age > oldest) oldest = age;
        any = true;
    }
    if (oldest_ms) *oldest_ms = oldest;
    return count;
}
/* Readiness is observed before poll atomically registers/rechecks its global
 * wake generation; channel waits retain their existing queue predicates. */
bool channel_service_pending(struct process *p, uint32_t service)
{
    for (struct channel *c=security_channels;c;c=c->security_next)
        if (c->service==service && !c->accepted && !c->revoked[0] && !c->revoked[1] &&
            c->subjects[1]==p->subject && channel_security_server_fd(c,p)>=0 &&
            security_subject_live(c->subjects[0]) && security_subject_live(c->subjects[1])) return true;
    return false;
}
/* fx-acceptwake: the POSIX listening-endpoint rule. POSIX accept() says a
 * listening socket "shall be readable" when a connection is available, and
 * poll() reports POLLIN for it. A registered service's listening descriptor
 * reports POLLIN exactly when SERVICE_ACCEPT (W32_SVC_ACCEPT for the Win32
 * namespace) would return a link for the polling process: the same role
 * check and the same pending-link predicate, so a server that accepts when
 * poll says so cannot spin. Never POLLHUP/POLLERR: a listener has no peer. */
int channel_listen_poll_events(struct process *p, const struct desktop_description *d)
{
    uint32_t service=d->u.listen.service;
    if (!security_process_live(p)) return 0;
    if (d->u.listen.w32) return w32_service_listen_ready && w32_service_listen_ready(p,service) ? POLLIN : 0;
    const struct ciuki_credential *cred=security_credential(p);
    if (security_service_server(service,cred ? cred->session_id : 0)!=p) return 0;
    return channel_service_pending(p,service) ? POLLIN : 0;
}
/* Installs a listening descriptor for the caller's registered service.
 * The caller (security.c call 101 or the Win32 service call) has checked
 * the registration; the descriptor carries no authority of its own: its
 * readiness re-checks the polling process's role every time. Noninheritable
 * (desktop_description_new) and close-on-exec; never an attachment
 * (channel_send attaches surfaces and ends of anonymous pipes only). */
int channel_service_listen(struct process *p, uint32_t service, bool w32, int32_t *fd)
{
    int slot=desktop_fd_slot(p,0);
    if (slot<0) return slot;
    struct desktop_description *d=desktop_description_new(DESKTOP_LISTEN,O_RDONLY);
    if (!d) return -ENFILE;
    d->u.listen.service=service; d->u.listen.w32=w32;
    p->fds[slot]=(struct proc_fd){&d->object,FD_CLOEXEC};
    if (net_fd_changed) net_fd_changed(p,(unsigned)slot);
    *fd=slot;
    return 0;
}
int channel_poll_events(struct desktop_description *d)
{
    struct channel *c = d->u.endpoint.channel; unsigned side = d->u.endpoint.side;
    if(c->npipe)return npipe_poll_events(d);
    if(c->mailslot)return mailslot_poll_events(d);
    if(c->pipe_buffer) {
        bool revoked=c->revoked[0]||c->revoked[1];
        if(!side)return (c->pipe_bytes||!c->open[1]||revoked?POLLIN:0)|(!c->open[1]||revoked?POLLHUP:0);
        return !c->open[0]||revoked?POLLERR:(c->pipe_bytes<4096?POLLOUT:0);
    }
    channel_security_timeout(c);
    bool revoked=c->revoked[0] || c->revoked[1];
    int events = (c->service ? channel_security_readable(c,side) : c->inbox[side].count!=0) || !c->open[side ^ 1] ? POLLIN : 0;
    if (!revoked && c->open[side ^ 1] && c->inbox[side ^ 1].count < CIUKI_CHANNEL_QUEUE_MAX) events |= POLLOUT;
    if (!c->open[side ^ 1] || revoked) events |= POLLHUP;
    return events;
}
/* fx-pollherd: the head on which net_poll registers a channel, pipe, named
 * pipe or mailslot end, or a listening descriptor (ciuki/pollwait.h). */
struct poll_head *channel_poll_head(struct desktop_description *d)
{
    if (d->kind == DESKTOP_LISTEN) return listen_head(d->u.listen.w32, d->u.listen.service);
    struct channel *c = d->u.endpoint.channel;
    if (c->mailslot) return mailslot_poll_head(d);
    return &c->poll[d->u.endpoint.side];
}
/* Called only for an actual blocking POLLIN wait, after poll's readiness
 * pass. Querying readiness (including timeout=0) must have no donation side
 * effects. The retained description, not an fd number, is the identity. */
bool channel_poll_depend(struct desktop_description *d, bool waiting)
{
    if(channel_is_pipe(d))return false;
    if (!ksync_depend) return false;
    struct channel *c = d->u.endpoint.channel;
    unsigned side = d->u.endpoint.side;
    if (waiting) {
        if (!c->service) c->reading[side] = true;
        channel_receive_owners(c);
        if (c->receive[side].owner) {
            ksync_depend(c->receive[side].owner, &c->receive[side], KSYNC_DEPEND_CHANNEL);
            if (g_current->depend_object == &c->receive[side]) g_current->depend_until_wake = true;
            return g_current->depend_object == &c->receive[side];
        }
    } else {
        if (g_current->depend_object == &c->receive[side]) ksync_depend(0, 0, 0);
        channel_reading_done(c, side);
    }
    return false;
}

/* Initial controller-installed handoff; ordinary inheritance never calls it.
 * No delivery/old request can survive the initial binding change. */
int channel_endpoint_handoff(struct process *parent, int32_t fd, struct process *child,
                             int32_t *child_fd, bool restricted)
{
    struct desktop_description *d=desktop_fd(parent,fd);
    if (!d || d->kind!=DESKTOP_CHANNEL) return -EBADF;
    struct channel *c=d->u.endpoint.channel; unsigned side=d->u.endpoint.side;
    if (!security_system(parent) || child->published || child->state!=PROC_PREPARING ||
        c->subjects[side]!=parent->subject || c->handed[side] || c->service ||
        c->inbox[0].head || c->inbox[1].head || c->revoked[0] || c->revoked[1]) return -EPERM;
    int slot=desktop_fd_slot(child,0);
    if (slot<0) return slot;
    int err=security_subject_get(child->subject);
    if (err) return err;
    security_subject_put(c->subjects[side]); c->subjects[side]=child->subject;
    c->handed[side]=true;
    if (restricted) d->object.inheritable=false;
    child->fds[slot]=parent->fds[fd]; parent->fds[fd]=(struct proc_fd){0};
    *child_fd=slot;
    return 0;
}
/* --- sec-k07 (begin): kernel-held notification endpoint ---
 * The W32SRV child's child_service_fd: side 0 belongs to the unpublished
 * child, side 1 is bound to the kernel subject and held only by the secure
 * console backend (no descriptor anywhere). The kernel posts at most one
 * pending 16-byte notification; the child sees POLLHUP when the session's
 * backend record releases its end. Never inheritable or attachable. */
int channel_kernel_endpoint(struct process *child, int32_t *child_fd, struct proc_object **kernel_end)
{
    if (!child || child->published || child->state!=PROC_PREPARING || !child_fd || !kernel_end) return -EPERM;
    int32_t fds[2];
    int err=channel_pair(child,fds);
    if (err) return err;
    struct desktop_description *u=desktop_fd(child,fds[0]), *k=desktop_fd(child,fds[1]);
    struct channel *c=k->u.endpoint.channel;
    err=security_subject_get(proc_supervisor()->subject);
    if (err) { desktop_close(child,fds[0]); desktop_close(child,fds[1]); return err; }
    security_subject_put(c->subjects[1]); c->subjects[1]=proc_supervisor()->subject;
    c->handed[0]=c->handed[1]=true;
    k->object.inheritable=u->object.inheritable=false;
    child->fds[fds[1]]=(struct proc_fd){0}; /* the reference moves to the kernel */
    *kernel_end=&k->object; *child_fd=fds[0];
    return 0;
}
int channel_kernel_notify(struct proc_object *end, const void *data, uint32_t length)
{
    if (!desktop_object_is_channel(end) || !data || length>CIUKI_MESSAGE_PAYLOAD_MAX) return -EINVAL;
    struct desktop_description *d=(struct desktop_description *)end;
    struct channel *c=d->u.endpoint.channel; unsigned peer=d->u.endpoint.side^1;
    if (c->revoked[0] || c->revoked[1] || !c->open[peer]) return -EPIPE;
    if (c->inbox[peer].count) return 0; /* level-triggered: one wakeup suffices */
    struct channel_message *m=kzalloc(sizeof(*m));
    if (!m) return -ENOMEM;
    m->wire.length=length; memcpy(m->wire.data,data,length);
    m->queued_ms=(uint32_t)g_ticks; /* fx-hungdump */
    struct channel_queue *q=&c->inbox[peer];
    if (q->tail) q->tail->next=m; else q->head=m;
    q->tail=m; q->count++;
    desktop_objects.messages++;
    channel_wake(c, peer);
    channel_poll(c, peer, POLLIN); /* fx-pollherd: queued only into an empty inbox */
    channel_w32_changed(c, peer); /* fx-w32wake: a kernel endpoint is never watched */
    return 1;
}
/* --- sec-k07 (end) --- */
/* The readiness coordinator is kernel-owned. A LOGON instance owns its fd,
 * while its death cannot discard a child's authenticated ready handshake.
 * Only this initial, unpublished binding and fixed-role recovery can install
 * the endpoint; it never travels through inheritance or attachments. */
int channel_control_bind(struct process *parent, int32_t fd)
{
    struct desktop_description *d=desktop_fd(parent,fd);
    if (!security_logon(parent) || !d || d->kind!=DESKTOP_CHANNEL) return -EPERM;
    struct channel *c=d->u.endpoint.channel;
    if (d->u.endpoint.side || c->service || c->subjects[0]!=parent->subject ||
        c->inbox[0].head || c->inbox[1].head || !c->handed[1] || c->handed[0]) return -EINVAL;
    int err=security_subject_get(proc_supervisor()->subject);
    if (err) return err;
    security_subject_put(c->subjects[0]); c->subjects[0]=proc_supervisor()->subject;
    c->handed[0]=true; c->readiness=true; d->object.inheritable=false;
    return 0;
}
int channel_control_install(struct process *p, struct proc_object *object)
{
    if (!security_logon(p) || !desktop_object_is_channel(object)) return -EPERM;
    struct desktop_description *d=(struct desktop_description *)object;
    struct channel *c=d->u.endpoint.channel;
    if (d->u.endpoint.side || c->service || c->subjects[0]!=proc_supervisor()->subject ||
        !c->handed[0] || c->revoked[0] || c->revoked[1]) return -ESRCH;
    int fd=desktop_fd_slot(p,0);
    if (fd<0) return fd;
    object->retain(object); p->fds[fd]=(struct proc_fd){object,FD_CLOEXEC};
    return fd;
}
static void channel_security_discard(struct channel *c)
{
    for (unsigned side=0;side<2;side++) {
        for (unsigned page=0;page<2;page++) {
            if (c->body_pages[side][page]) pmm_free(c->body_pages[side][page]);
            c->body_pages[side][page]=0;
        }
        struct channel_message *m=c->inbox[side].head;
        c->inbox[side]=(struct channel_queue){0};
        while (m) {
            struct channel_message *next=m->next;
            channel_message_free(m); desktop_objects.messages--; m=next;
        }
    }
    if (c->exchange) { c->exchange=false; service_exchanges--; }
    c->complete[0]=c->complete[1]=false;
    c->received[0]=c->received[1]=0;
    c->delivered[0]=c->delivered[1]=0;
    c->drained[0]=c->drained[1]=false;
    c->replying=false;
    channel_receive_owners(c);
}
static void channel_security_timeout(struct channel *c)
{
    if (!c->service || !c->exchange) return;
    if (!security_subject_live(c->subjects[0]) || !security_subject_live(c->subjects[1]) ||
        ((!c->admitted || (c->replying && !c->complete[1])) && g_ticks>=c->deadline)) {
        channel_security_discard(c); c->revoked[0]=c->revoked[1]=true;
        channel_wake(c, 0); channel_wake(c, 1);
        channel_poll(c, 0, 0); channel_poll(c, 1, 0); /* fx-pollherd: both hang up */
    }
}
static int channel_security_server_fd(const struct channel *c, const struct process *p)
{
    for (unsigned fd=0;fd<CIUKI_OPEN_MAX;fd++) {
        struct desktop_description *d=desktop_fd(p,(int32_t)fd);
        if (d && d->kind==DESKTOP_CHANNEL && d->u.endpoint.channel==c && d->u.endpoint.side==1)
            return (int)fd;
    }
    return -EBADF;
}
static void channel_security_reclaim(struct channel *c)
{
    if (!c->service || c->accepted) return;
    /* OWNER is the kernel supervisor, outside the published process table. */
    struct process *server=proc_supervisor();
    if (server->subject!=c->subjects[1]) server=proc_find(security_subject_pid(c->subjects[1]));
    if (!server || server->subject!=c->subjects[1]) return;
    int fd=channel_security_server_fd(c,server);
    if (fd<0) return;
    struct proc_object *endpoint=server->fds[fd].object;
    /* Hold the exact object across duplicate detachment and recursive close
     * hooks. A reused original fd belongs to somebody else. No allocation,
     * user copy or voluntary scheduling point occurs in this cleanup. */
    endpoint->retain(endpoint);
    for (unsigned i=0;i<CIUKI_OPEN_MAX;i++)
        if (server->fds[i].object==endpoint) desktop_close(server,(int32_t)i);
    endpoint->release(endpoint); /* May free c; callers must own an end or stop using c. */
}
/* The subject's exit. fx-instexit round 3 (design review P2-2): a side of an
 * anonymous pipe that is still held for a live process of the bound
 * credential (channel_end_held: its descriptor, an end queued for it, the
 * waiting send of another live process) is not revoked: Windows keeps a pipe
 * while any process has a handle to it, and an inherited or duplicated handle
 * refers to the same pipe object as its creator's (Microsoft Learn "Anonymous
 * Pipe Operations": "An anonymous pipe exists until all pipe handles, both
 * read and write, have been closed"; "Handle Inheritance": "A duplicated or
 * inherited handle is a unique value, but it refers to the same object as the
 * original handle"; "Pipe Handle Inheritance"; CloseHandle). The side stays
 * bound to the ended subject, whose credential every later use is still
 * checked against (channel_pipe_rw, channel_pipe_end, channel_process_prepare),
 * so only that credential can use it and no close revokes it again; it closes
 * at its last release. A credential includes its session, and a holder counts
 * only while it is live: a side nobody of that credential holds, and every
 * side at the end of the session, is revoked as before. Message endpoints,
 * whose peer is one process, and service links are revoked as before. */
void channel_security_revoke(struct process *p)
{
    for (struct channel *c=security_channels,*next;c;c=next) {
        next=c->security_next;
        for (unsigned side=0;side<2;side++) if (c->subjects[side]==p->subject) {
            if (c->pipe_buffer && c->open[side] && !c->revoked[side] && channel_end_held(p,0,c,side)) continue;
            c->revoked[side]=true;
            if (c->service) channel_security_discard(c);
            channel_receive_owners(c);
            channel_wake(c, 0); channel_wake(c, 1);
            channel_w32_changed(c, 0); channel_w32_changed(c, 1); /* fx-w32wake: the peer's hang-up */
            channel_poll(c, 0, 0); channel_poll(c, 1, 0); /* fx-pollherd: the same for native polls */
        }
        if (c->revoked[0] || c->revoked[1]) channel_security_reclaim(c);
    }
}
static int channel_security_frame(struct channel *c, unsigned side, const struct ciuki_message *m)
{
    uint32_t h[16];
    if (m->fd_count || m->length<64) return -EINVAL;
    memcpy(h,m->data,64);
    uint64_t id=(uint64_t)h[6]|(uint64_t)h[7]<<32;
    if (h[0]!=0x31435343 || h[1]!=1 || h[2]!=64 || h[3]!=c->service ||
        h[5]!=(side ? 2u : 1u) || !id || h[8]!=c->generation[side] ||
        h[9]>192 || m->length!=64+h[9] || h[13]>8192 ||
        h[14]>h[13] || h[9]>h[13]-h[14] || h[15] ||
        (!h[9] && h[13]) || (int32_t)h[12]>0 || (!side && h[12]) || (h[12] && h[13])) return -EINVAL;
    /* sec-own: OWNER (service 3) adds the query operations 8..14.
     * sec-user-03: LOGON (service 5) adds private UI_STATE=8 (LOGON_UI) and
     * SESSION_EVENT=9 (same-session DESKTOP); LOGON authorizes each route.
     * sec-user-04: AUTH (service 1) adds ENROLL_SOURCE=8 (LOGON) and LOGON
     * adds its ENROLL_SOURCE=10 relay (LOGON_UI). */
    /* fx-sshcmd: service 7, the console bridge, defines its own operations (apps/desktop). */
    static const uint32_t max_op[]={0,8,9,14,0xffffffffu,10,0xffffffffu,0xffffffffu,0xffffffffu};   /* 8: PRINT defines its own */
    if (!h[4] || h[4]>max_op[c->service]) return -EOPNOTSUPP;
    bool first=!c->exchange;
    if (first) {
        if (side || h[14] || id<=c->last_request_id) return -EINVAL;
        if (service_exchanges>=CIUKI_SECURITY_SERVICE_PENDING_MAX) return -EAGAIN;
    } else {
        if (id!=c->request_id) return -EBUSY;
        if (c->complete[side]) return -EINVAL;
        if (side && (!c->admitted || !c->complete[0] || !c->drained[1])) return -EAGAIN;
        uint32_t *base=side ? c->reply_header : c->frame_header;
        if (!side || c->replying) {
            for (unsigned i=0;i<16;i++)
                if (i!=9 && i!=14 && h[i]!=base[i]) return -EINVAL;
        } else if (h[4]!=c->frame_header[4] || h[14]) return -EINVAL;
    }
    if (h[14]!=c->received[side]) return -EINVAL;
    /* Reassemble at most two pages per exchange. The request must drain and
     * release its pages before reply preparation. An allocation per
     * fragment would turn an 8192-byte body into 8192 queued descriptions for
     * one-byte fragments and defeat the frozen memory bound. */
    uint32_t pages[2]={0};
    if (first || (side && !c->replying)) {
        for (unsigned i=0;i<(h[13]+PAGE_SIZE-1)/PAGE_SIZE;i++) {
            pages[i]=pmm_alloc();
            if (!pages[i]) {
                for (unsigned j=0;j<i;j++) pmm_free(pages[j]);
                return -ENOMEM;
            }
        }
        if (c->revoked[0] || c->revoked[1] || !security_subject_live(c->subjects[0]) ||
            !security_subject_live(c->subjects[1])) {
            for (unsigned i=0;i<2;i++) if (pages[i]) pmm_free(pages[i]);
            return -ESRCH;
        }
        memcpy(c->body_pages[side],pages,sizeof(pages));
    }
    if (first) {
        c->exchange=true; service_exchanges++; c->admitted=false;
        c->request_id=c->last_request_id=id;
        c->deadline=g_ticks+CIUKI_SECURITY_SERVICE_TIMEOUT_MS;
        memcpy(c->frame_header,h,64);
    }
    if (side && !c->replying) {
        memcpy(c->reply_header,h,64); c->replying=true;
        c->deadline=g_ticks+CIUKI_SECURITY_SERVICE_TIMEOUT_MS;
    }
    for (unsigned i=0;i<h[9];i++) {
        uint32_t at=h[14]+i;
        ((uint8_t *)P2V(c->body_pages[side][at/PAGE_SIZE]))[at%PAGE_SIZE]=m->data[64+i];
    }
    c->received[side]+=h[9];
    if (c->received[side]==h[13]) c->complete[side]=true;
    channel_sent(c, side, false, false);
    return 0;
}
static void channel_security_message(struct channel *c, unsigned side, struct ciuki_message *out)
{
    unsigned sender=side^1;
    uint32_t header[16]; memcpy(header,sender ? c->reply_header : c->frame_header,sizeof(header));
    uint32_t offset=c->delivered[side],bytes=c->received[sender]-offset;
    if (bytes>CIUKI_SECURITY_SERVICE_FRAGMENT_MAX) bytes=CIUKI_SECURITY_SERVICE_FRAGMENT_MAX;
    header[9]=bytes; header[14]=offset;
    *out=(struct ciuki_message){.length=64+bytes,.sender_pid=security_subject_pid(c->subjects[sender])};
    memcpy(out->data,header,sizeof(header));
    for (unsigned i=0;i<bytes;i++) {
        uint32_t at=offset+i;
        out->data[64+i]=((const uint8_t *)P2V(c->body_pages[sender][at/PAGE_SIZE]))[at%PAGE_SIZE];
    }
}
/* fx-acceptwake: a published pending link wakes the server wherever it
 * waits: the W32 service wait (w32_changed_wake) and poll, as a delivered
 * message does in channel_send. Same context and rules: thread context of
 * the connecting process, no lock held, no allocation. fx-pollherd: only
 * the polls of listening descriptors scan again, not every poller; round
 * 2: only those of the link's namespace and service. */
void channel_service_offered(bool w32, uint32_t service)
{
    if (w32_changed_wake) w32_changed_wake();
    uint32_t f = irq_save();
    poll_wake(listen_head(w32, service), POLLIN);
    irq_restore(f);
}
/* fx-pollherd round 2: a listening descriptor's readiness also reads the
 * caller's service role (security_service_server, the Win32 registration),
 * so a change of who serves a service is published as a pending link is:
 * a role holder becoming live (proc_publish) and a Win32 registration
 * (W32_SVC_REGISTER). Rare; every listener head is walked (a role maps to
 * several services and both namespaces). Thread context. Before, nothing
 * published it: a poll already waiting kept waiting until another link. */
void channel_service_roles_changed(void)
{
    uint32_t f = irq_save();
    for (unsigned n = 0; n < 2; n++)
        for (unsigned s = 0; s < LISTEN_HEADS; s++) poll_wake(&listen_poll[n][s], POLLIN);
    irq_restore(f);
}
static void channel_link_output(struct channel *c, unsigned side, int32_t fd, struct ciuki_security_link *out)
{
    struct security_subject *peer=c->subjects[side^1];
    *out=(struct ciuki_security_link){.version=1,.size=64,.service=c->service,
        .endpoint_fd=fd,.endpoint_generation=c->generation[side],
        .server_role=security_subject_role(c->subjects[1]),.peer_pid=security_subject_pid(peer),
        .peer_process_generation=security_subject_process_generation(peer),.peer_role=security_subject_role(peer),
        .session_id=security_subject_credential(c->subjects[0])->session_id,.service_generation=c->service_generation};
    if (side==1 && c->service==CIUKI_SECURITY_SERVICE_ACCOUNTS && security_subject_ssh_profile(peer))
        out->flags=CIUKI_SECURITY_LINK_SSH_PROFILE;
}
int channel_security_link(struct process *p, uint32_t operation, const struct ciuki_security_link *in,
                          struct ciuki_security_link *out, uint32_t *result)
{
    if (operation==CIUKI_SECURITY_SERVICE_CANCEL) {
        struct desktop_description *d=desktop_fd(p,in->endpoint_fd);
        if (!d || d->kind!=DESKTOP_CHANNEL) return -EBADF;
        struct channel *c=d->u.endpoint.channel; unsigned side=d->u.endpoint.side;
        if (!c->service || c->service!=in->service || side ||
            c->subjects[0]!=p->subject) return -EACCES;
        if (c->generation[0]!=in->endpoint_generation) return -EAGAIN;
        uint64_t id=(uint64_t)in->request_id_lo|((uint64_t)in->request_id_hi<<32);
        channel_security_timeout(c);
        *result=c->exchange && c->request_id==id && !c->admitted && !c->revoked[0] && !c->revoked[1];
        /* Also drop late replies for admitted/unknown cancellation. An admitted
         * worker's retained subject revokes and its durable protocol recovers. */
        channel_security_discard(c); c->revoked[0]=c->revoked[1]=true;
        channel_wake(c, 0); channel_wake(c, 1);
        channel_poll(c, 0, 0); channel_poll(c, 1, 0); /* fx-pollherd: both hang up */
        channel_security_reclaim(c);
        return 0;
    }
    if (operation==CIUKI_SECURITY_SERVICE_LISTEN) {
        const struct ciuki_credential *cred=security_credential(p);
        if (security_service_server(in->service,cred ? cred->session_id : 0)!=p) return -EPERM;
        int32_t fd=-1; int err=channel_service_listen(p,in->service,false,&fd);
        if (err) return err;
        *out=(struct ciuki_security_link){.version=1,.size=64,.service=in->service,.endpoint_fd=fd,
            .server_role=security_role(p),.session_id=cred ? cred->session_id : 0,
            .service_generation=security_role_generation(p)};
        return 0;
    }
    if (operation==CIUKI_SECURITY_SERVICE_ACCEPT) {
        const struct ciuki_credential *cred=security_credential(p);
        struct process *server=security_service_server(in->service,cred ? cred->session_id : 0);
        if (server!=p) return -EPERM;
        for (struct channel *c=security_channels;c;c=c->security_next) {
            if (c->service!=in->service || c->accepted || c->subjects[1]!=p->subject ||
                c->revoked[0] || c->revoked[1] || !security_subject_live(c->subjects[0])) continue;
            int fd=channel_security_server_fd(c,p);
            if (fd<0) continue;
            c->accepted=true; channel_receiving(c,1); channel_link_output(c,1,fd,out); return 0;
        }
        return -EAGAIN;
    }
    int err=security_service_allowed(p,in->service);
    if (err) return err;
    const struct ciuki_credential *cred=security_credential(p);
    struct process *server=security_service_server(in->service,cred->session_id);
    if (!server) return -ESRCH;
    uint32_t generation=security_role_generation(server);
    int32_t fds[2]; err=channel_connect_as(p,server,fds,in->service==CIUKI_SECURITY_SERVICE_DESKTOP);
    if (err) return err;
    if (security_service_server(in->service,cred->session_id)!=server ||
        security_role_generation(server)!=generation || security_service_allowed(p,in->service)) {
        desktop_close(p,fds[0]); desktop_close(server,fds[1]); return -EAGAIN;
    }
    struct desktop_description *d=desktop_fd(p,fds[0]);
    struct channel *c=d->u.endpoint.channel;
    c->service=in->service; c->service_generation=generation;
    d->object.inheritable=false; desktop_fd(server,fds[1])->object.inheritable=false;
    channel_link_output(c,0,fds[0],out);
    channel_service_offered(false,in->service);
    return 0;
}
/* fx-xf5 round 3 (abi.h CIUKI_SECURITY_SERVICE_FILE). PUT: the client end
 * of a live service link (its bound subject) sets `slot` to `o` (NULL
 * empties it); the slot's previous file is released. The link takes the
 * caller's reference only on success. TAKE: the server end of the accepted
 * link moves the slot's file into its descriptor table, close-on-exec. */
static struct channel *channel_file_link(struct process *p, int32_t fd, unsigned side)
{
    struct desktop_description *d = desktop_fd(p, fd);
    if (!d || d->kind != DESKTOP_CHANNEL || channel_is_pipe(d)) return 0;
    struct channel *c = d->u.endpoint.channel;
    if (c->npipe || c->mailslot || !c->service || d->u.endpoint.side != side ||
        !security_subject_matches(c->subjects[side], p) || c->revoked[0] || c->revoked[1] ||
        !c->open[0] || !c->open[1] || (side && !c->accepted)) return 0;
    return c;
}
int channel_security_file_put(struct process *p, int32_t fd, uint32_t slot, struct proc_object *o, uint32_t access)
{
    if (slot >= CIUKI_SECURITY_FILE_SLOTS) return -EINVAL;
    if (!desktop_fd(p, fd)) return -EBADF;
    struct channel *c = channel_file_link(p, fd, 0);
    if (!c) return -EACCES;
    struct proc_object *old = c->files[slot];
    c->files[slot] = o; c->file_access[slot] = o ? access : 0;
    if (old) old->release(old);
    return 0;
}
int channel_security_file_take(struct process *p, int32_t fd, uint32_t slot, int32_t *out, uint32_t *access)
{
    if (slot >= CIUKI_SECURITY_FILE_SLOTS) return -EINVAL;
    if (!desktop_fd(p, fd)) return -EBADF;
    struct channel *c = channel_file_link(p, fd, 1);
    if (!c) return -EACCES;
    if (!c->files[slot]) return -ENOENT;
    int target = desktop_fd_slot(p, 0);
    if (target < 0) return -EMFILE;
    p->fds[target] = (struct proc_fd){ c->files[slot], FD_CLOEXEC };
    *out = target; *access = c->file_access[slot];
    c->files[slot] = 0; c->file_access[slot] = 0;
    return 0;
}
/* Private readiness dequeue. It consumes only the exact retained child end,
 * with no user pointers, copied PID lookup, attachments or scheduling point. */
int channel_kernel_receive(struct process *p, int32_t fd, struct ciuki_message *out)
{
    struct desktop_description *d=desktop_fd(p,fd);
    if (!d || d->kind!=DESKTOP_CHANNEL) return -EBADF;
    struct channel *c=d->u.endpoint.channel; unsigned side=d->u.endpoint.side;
    if (!security_logon(p) || !security_subject_matches(c->subjects[side],p) || c->revoked[0] || c->revoked[1] ||
        !security_subject_live(c->subjects[side^1])) return -ESRCH;
    struct channel_queue *q=&c->inbox[side]; struct channel_message *m=q->head;
    if (!m) return -EAGAIN;
    if (m->wire.fd_count) return -EINVAL;
    *out=m->wire; q->head=m->next; if (!q->head) q->tail=0;
    q->count--; desktop_objects.messages--; channel_message_free(m);
    return 1;
}

void channel_security_poll(void)
{
    for (struct channel *c=security_channels,*next;c;c=next) {
        next=c->security_next;
        channel_security_timeout(c);
        if (c->revoked[0] || c->revoked[1]) channel_security_reclaim(c);
    }
}
uint32_t channel_peer_service(const struct security_peer *peer)
{
    if (!channel_peer_live(peer)) return 0;
    const struct desktop_description *d=(const struct desktop_description *)peer->endpoint;
    struct channel *c=d->u.endpoint.channel;
    return c->accepted && d->u.endpoint.side==1 ? c->service : 0;
}

/* PID 1 is the registered OWNER endpoint. This private dequeue uses the
 * production frame reassembly, charges and cancellation admission boundary;
 * no SYSTEM user process can use it as an unframed forwarding route. */
bool channel_owner_pending(void)
{
    for(struct channel *c=security_channels;c;c=c->security_next)
        if(c->service==3 && !c->revoked[0] && !c->revoked[1] && channel_security_readable(c,1)) return true;
    return false;
}
void channel_owner_reap(void)
{
    struct process *p=proc_supervisor();
    if(!p || security_role(p)!=CIUKI_SECURITY_ROLE_OWNER) return;
    for(unsigned fd=0;fd<CIUKI_OPEN_MAX;fd++) {
        struct desktop_description *d=desktop_fd(p,(int32_t)fd);
        if(!d || d->kind!=DESKTOP_CHANNEL || d->u.endpoint.side!=1) continue;
        struct channel *c=d->u.endpoint.channel;
        if(c->service!=3 || !c->accepted || (c->open[0] && !c->revoked[0] && !c->revoked[1] && security_subject_live(c->subjects[0]))) continue;
        /* A worker may still retain this exact endpoint. Detach only PID 1's
         * fd; its retained exchange remains valid for durable completion and
         * rejects any late reply through the revoked peer. */
        channel_security_discard(c); c->revoked[0]=c->revoked[1]=true;
        desktop_close(p,(int32_t)fd);
    }
}
int channel_owner_next(struct owner_exchange *exchange,void *body,size_t cap,size_t *bytes)
{
    if(!exchange || !body || !bytes || cap<CIUKI_SECURITY_SERVICE_BODY_MAX) return -EINVAL;
    memset(exchange,0,sizeof(*exchange)); *bytes=0;
    struct process *p=proc_supervisor();
    if(!p || security_role(p)!=CIUKI_SECURITY_ROLE_OWNER || !security_system(p)) return -EPERM;
    for(struct channel *c=security_channels;c;c=c->security_next) {
        if(c->service!=CIUKI_SECURITY_SERVICE_OWNER || c->subjects[1]!=p->subject) continue;
        channel_security_timeout(c);
        if(c->revoked[0] || c->revoked[1] || !channel_security_readable(c,1)) continue;
        int fd=channel_security_server_fd(c,p); if(fd<0) continue;
        c->accepted=true;
        int e=channel_peer_get(p,fd,&exchange->peer); if(e) return e;
        e=security_subject_acquire_endpoint(p,fd,c->generation[1],&exchange->subject);
        if(e || !channel_peer_live(&exchange->peer) || c->revoked[0] || c->revoked[1] || !channel_security_readable(c,1)) {
            channel_owner_done(exchange); return e?e:-ESRCH;
        }
        /* Allocation above may have yielded. The retained endpoint and exact
         * exchange must still be the one admitted; fd numbers are insufficient. */
        struct desktop_description *d=desktop_fd(p,fd);
        if(!d || &d->object!=exchange->peer.endpoint || d->u.endpoint.channel!=c) { channel_owner_done(exchange); return -ESRCH; }
        memcpy(exchange->header,c->frame_header,64); *bytes=c->received[0];
        c->admitted=true;
        for(unsigned i=0;i<c->received[0];i++) ((uint8_t *)body)[i]=((uint8_t *)P2V(c->body_pages[0][i/PAGE_SIZE]))[i%PAGE_SIZE];
        c->delivered[1]=c->received[0]; c->drained[1]=true;
        channel_receiving(c,1);
        for(unsigned i=0;i<2;i++) { if(c->body_pages[0][i]) pmm_free(c->body_pages[0][i]); c->body_pages[0][i]=0; }
        return 1;
    }
    return -EAGAIN;
}
int channel_owner_reply(struct owner_exchange *exchange,int status,const void *body,size_t bytes)
{
    if(!exchange || !exchange->subject || status>0 || (status && bytes) || bytes>CIUKI_SECURITY_SERVICE_BODY_MAX || (!body && bytes)) return -EINVAL;
    if(!channel_peer_live(&exchange->peer) || !security_subject_live(exchange->subject)) return -ESRCH;
    struct desktop_description *d=(struct desktop_description *)exchange->peer.endpoint;
    struct channel *c=d->u.endpoint.channel;
    if(d->u.endpoint.side!=1 || c->service!=3 || !c->exchange || !c->admitted || !c->drained[1] ||
       memcmp(c->frame_header,exchange->header,64)) return -ESRCH;
    size_t offset=0;
    do {
        unsigned n=bytes-offset>192?192:(unsigned)(bytes-offset);
        struct ciuki_message message={.length=64+n}; uint32_t h[16]; memcpy(h,exchange->header,64);
        h[5]=2; h[8]=c->generation[1]; h[9]=n; h[12]=(uint32_t)status; h[13]=(uint32_t)bytes; h[14]=(uint32_t)offset;
        memcpy(message.data,h,64); if(n) memcpy(message.data+64,(const uint8_t *)body+offset,n);
        int e=channel_security_frame(c,1,&message);
        if(e) { channel_security_discard(c); c->revoked[0]=c->revoked[1]=true; return e; }
        offset+=n;
    } while(offset<bytes);
    channel_wake(c,0); channel_poll(c,0,POLLIN); return 0; /* fx-pollherd: the client's reply */
}
void channel_owner_done(struct owner_exchange *exchange)
{
    if(!exchange) return;
    security_subject_put(exchange->subject); channel_peer_put(&exchange->peer); memset(exchange,0,sizeof(*exchange));
}
#include "channel_npipe.inc"
#include "channel_mailslot.inc"
