/* Sparse per-thread queues, fixed MSG records and explicit sent-message relay.
 * Pointer payloads are copied only for the three contracted messages.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
#include <ciuki/security.h>
#include "../../probes/play_observer.h"
#pragma weak play_runtime_input
#pragma weak play_runtime_input_queued
struct w32_send {
    struct w32_send *next;
    struct process *payer;
    uint32_t token, sender, receiver, value, error, bytes, output;
    void *buffer;
    bool replied, delivered, notify;
};
struct w32_message_node {
    struct w32_message_node *next;
    struct ciuki_w32_message message;
    struct w32_send *send;
    uint32_t bits;
};
static struct w32_send *sends;
static uint32_t next_send = 1;
static struct proc_thread *thread_id(uint32_t tid)
{
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->tid == tid && t->w32 && !t->w32->ending)
            return t;
    }
    return 0;
}
static uint32_t queue_charge(uint32_t bytes)
{
    if (bytes > KHEAP_MAX_REQUEST)
        return PAGE_ALIGN_UP(bytes);
    uint32_t charge = 32;
    while (charge < bytes + 8)
        charge *= 2;
    return charge;
}
static void *queue_alloc(struct process *p, uint32_t bytes)
{
    uint32_t charge = queue_charge(bytes);
    if (charge > 4 * 1024 * 1024 - p->w32->private_bytes)
        return 0;
    void *b = w32_alloc(bytes);
    if (b) {
        w32_accounts.metadata_bytes -= bytes;
        p->w32->private_bytes += charge;
        w32_accounts.private_bytes += charge;
    }
    return b;
}
static void queue_free(struct process *p, void *buffer, uint32_t bytes)
{
    if (buffer) {
        uint32_t charge = queue_charge(bytes);
        p->w32->private_bytes -= charge;
        w32_accounts.private_bytes -= charge;
        w32_accounts.metadata_bytes += bytes;
        w32_free(buffer, bytes);
    }
}
static struct w32_object *queue_for(struct proc_thread *t, bool create)
{
    if (!t || !t->w32)
        return 0;
    if (!t->w32->queue && create) {
        t->w32->queue = w32_object_new(W32_OBJ_QUEUE);
        if (t->w32->queue)
            t->w32->queue->u.queue.tid = t->tid;
    }
    return t->w32->queue;
}
/* fx-q3msg: queue status publication (abi.h CIUKI_W32_QUEUE_STATUS, the
 * model of Wine 10.0 server/queue.c set_queue_bits/clear_queue_bits writing
 * queue_shm_t). Writers run with interrupts off, so a record never changes
 * under another writer; a reader that is preempted between two words sees
 * the next state on its next check, as it would after a kernel call. */
#pragma weak w32_status_desktop
extern bool lease_input_pending(const struct process *) __attribute__((weak));
extern bool lease_input_cover(const struct process *) __attribute__((weak));   /* fx-scperf */
#include <ciuki/lease_input.h>
#pragma weak lease_input_message_call /* fx-sclat */
static volatile struct ciuki_w32_queue_status *status_page(struct process *p)
{
    return p && p->w32 && p->w32->status_frame ? P2V(p->w32->status_frame) : 0;
}
void w32_status_thread(struct proc_thread *t)
{
    if (!t || !t->w32) return;
    uint32_t f = irq_save();
    volatile struct ciuki_w32_queue_status *s = status_page(t->process);
    struct w32_object *q = t->w32->queue;
    if (s && q && !t->w32->ending) {
        unsigned slot = t->w32->status_slot;
        if (!slot || slot > CIUKI_W32_QUEUE_THREADS || s->threads[slot - 1].tid != t->tid) {
            slot = 0;
            for (unsigned i = 0; i < CIUKI_W32_QUEUE_THREADS && !slot; i++)
                if (s->threads[i].tid == t->tid) slot = i + 1;
            for (unsigned i = 0; i < CIUKI_W32_QUEUE_THREADS && !slot; i++)
                if (!s->threads[i].tid) slot = i + 1;
        }
        t->w32->status_slot = slot;
        if (slot) {
            volatile struct ciuki_w32_queue_thread *r = &s->threads[slot - 1];
            r->queued = q->u.queue.bits | (q->u.queue.quit ? W32_QS_POSTMESSAGE : 0);
            r->synthetic = q->u.queue.synthetic;
            r->changed = q->u.queue.changed;
            r->services = t->w32->session_pending || t->w32->font_pending || t->w32->shell_pending ?
                CIUKI_W32_QUEUE_SESSION : 0;
            r->sequence = r->sequence + 1;
            __asm__ volatile("" ::: "memory");
            r->tid = t->tid;   /* last: a reader never takes a half-written new record */
            s->sequence = s->sequence + 1;
        }
    }
    irq_restore(f);
}
void w32_status_threads(void)
{
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->w32 && t->w32->status_slot) w32_status_thread(t);
    }
}
void w32_status_forget(struct proc_thread *t)
{
    if (!t || !t->w32) return;
    uint32_t f = irq_save();
    volatile struct ciuki_w32_queue_status *s = status_page(t->process);
    unsigned slot = t->w32->status_slot;
    if (s && slot && slot <= CIUKI_W32_QUEUE_THREADS && s->threads[slot - 1].tid == t->tid) {
        s->threads[slot - 1].tid = 0;
        s->sequence = s->sequence + 1;
    }
    t->w32->status_slot = 0;
    irq_restore(f);
}
/* Process flags. DESKTOP is set whenever USER's read could return anything
 * (a message, a hang-up) or the process has no desktop link the kernel can
 * check: USER then reads as it always did. */
void w32_status_process(struct process *p)
{
    uint32_t f = irq_save();
    volatile struct ciuki_w32_queue_status *s = status_page(p);
    if (s && p->state == PROC_LIVE) {
        uint32_t flags = (!w32_status_desktop || w32_status_desktop(p) ? CIUKI_W32_QUEUE_DESKTOP : 0) |
            (lease_input_pending && lease_input_pending(p) ? CIUKI_W32_QUEUE_LEASE : 0) |
            (lease_input_cover && lease_input_cover(p) ? CIUKI_W32_QUEUE_LEASE_COVER : 0) |
            (p->w32->input_idle && !p->w32->launch_feedback_until ? CIUKI_W32_QUEUE_IDLE : 0);
        if (s->flags != flags || s->desktop != p->w32->endpoint[0]) {
            s->desktop = p->w32->endpoint[0];
            s->flags = flags;
            s->sequence = s->sequence + 1;
        }
    } else if (s) {
        s->flags = CIUKI_W32_QUEUE_DESKTOP;
    }
    irq_restore(f);
}
uint32_t w32_queue_bits(struct proc_thread *t)
{
    struct w32_object *q = queue_for(t, false);
    return q ? q->u.queue.bits | q->u.queue.synthetic | (q->u.queue.quit ? W32_QS_POSTMESSAGE : 0) : 0;
}
uint32_t w32_queue_changed(struct proc_thread *t)
{
    struct w32_object *q = queue_for(t, false);
    return q ? q->u.queue.changed & w32_queue_bits(t) : 0;
}
static void queue_classes(struct w32_object *q, uint32_t bits, bool add)
{
    for (unsigned i = 0; i < 8; i++)
        if (bits & (1u << i)) {
            if (add)
                q->u.queue.classes[i]++;
            else
                q->u.queue.classes[i]--;
            if (q->u.queue.classes[i])
                q->u.queue.bits |= 1u << i;
            else
                q->u.queue.bits &= ~(1u << i);
        }
}
static void node_free(struct w32_object *q, struct w32_message_node *n)
{
    queue_classes(q, n->bits, false);
    struct proc_thread *owner = thread_id(q->u.queue.tid);
    /* During cleanup the thread is ending but still occupies its process slot. */
    if (!owner)
        for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
            struct proc_thread *t = proc_thread_slot(i);
            if (t && t->tid == q->u.queue.tid) {
                owner = t;
                break;
            }
        }
    if (owner && owner->process->w32)
        queue_free(owner->process, n, sizeof(*n));
    else
        kfree(n);
    w32_accounts.messages--;
}
void w32_queue_destroy(struct w32_object *q)
{
    struct w32_message_node *n = q->u.queue.head;
    while (n) {
        struct w32_message_node *next = n->next;
        if (n->send) {
            n->send->replied = true;
            n->send->error = 1062;
        }
        node_free(q, n);
        n = next;
    }
}
static void remove_send_node(struct w32_send *s)
{
    for (struct w32_object *q = w32_objects; q; q = q->next)
        if (q->type == W32_OBJ_QUEUE) {
            struct w32_message_node **at = (struct w32_message_node **)&q->u.queue.head, *last = 0;
            while (*at) {
                struct w32_message_node *n = *at;
                if (n->send == s) {
                    *at = n->next;
                    node_free(q, n);
                } else {
                    last = n;
                    at = &n->next;
                }
            }
            q->u.queue.tail = last;
        }
}
static void send_free(struct w32_send *s)
{
    struct w32_send **at = &sends;
    while (*at && *at != s)
        at = &(*at)->next;
    if (*at)
        *at = s->next;
    remove_send_node(s);
    queue_free(s->payer, s->buffer, s->bytes);
    queue_free(s->payer, s, sizeof(*s));
}
void w32_messages_thread_died(struct proc_thread *t)
{
    for (struct w32_send *s = sends, *next; s; s = next) {
        next = s->next;
        if (s->sender == t->tid)
            send_free(s);
        else if (s->receiver == t->tid) {
            if (s->notify) { send_free(s); continue; }
            s->replied = true;
            s->error = 1062;
        }
    }
}
/* fx-wormsmatch: a mouse move joins the one still queued. Windows keeps no
 * WM_MOUSEMOVE per hardware motion: "a WM_MOUSEMOVE is generated if the
 * mouse has moved since the last time this thread retrieved a mouse
 * message" (R. Chen, The Old New Thing 2011-12-19, "Paint messages will
 * come in as fast as you let them"); Wine 10.0 server/queue.c
 * merge_mousemove gives the last queued input message, when it is a
 * WM_MOUSEMOVE of the same window (or either has none) and no sent
 * message, the new wParam, lParam, position and time. Here the newest
 * queued input record (keyboard, motion or button; posted messages are
 * another class) takes the new motion when it is a WM_MOUSEMOVE, so the
 * input order is kept. Trial upd12r: Worms Armageddon's front end found a
 * WM_MOUSEMOVE at each of its 133 idle checks in 3.4 s while the mouse
 * moved (MFC 4.2 MLF_SHOWONIDLE never showed the next screen, and its
 * idle-time renderer drew no frame), the clicks queued behind them. */
static bool merge_mousemove(struct w32_object *q, const struct ciuki_w32_message *message)
{
    struct w32_message_node *last = 0;
    for (struct w32_message_node *n = q->u.queue.head; n; n = n->next)
        if (!n->send && (n->bits & (W32_QS_KEY | W32_QS_MOUSEMOVE | W32_QS_MOUSEBUTTON)))
            last = n;
    if (!last || last->bits != W32_QS_MOUSEMOVE || last->message.message != message->message)
        return false;
    if (last->message.window && message->window && last->message.window != message->window)
        return false;
    last->message.wparam = message->wparam;
    last->message.lparam = message->lparam;
    last->message.x = message->x;
    last->message.y = message->y;
    last->message.time = message->time ? message->time : (uint32_t)w32_now();
    return true;
}
static uint32_t enqueue(
    struct proc_thread *target, const struct ciuki_w32_message *message, uint32_t bits, struct w32_send *send)
{
    struct w32_object *q = queue_for(target, true);
    if (!q)
        return 8;
    if (!send && bits == W32_QS_MOUSEMOVE && message->message == 0x200u /* WM_MOUSEMOVE */ &&
        merge_mousemove(q, message)) {
        q->u.queue.changed |= bits; /* new input since the last look (GetQueueStatus, MsgWait) */
        if (play_runtime_input_queued)
            play_runtime_input_queued(target->process, message->message, message->wparam, message->time);
        w32_status_thread(target);
        w32_changed_wake();
        return 0;
    }
    if (!send && q->u.queue.count >= W32_MESSAGE_MAX)
        return 1816;
    struct w32_message_node *n = queue_alloc(target->process, sizeof(*n));
    if (!n)
        return 1816;
    n->message = *message;
    if (!n->message.time) n->message.time = (uint32_t)w32_now();
    n->bits = bits;
    n->send = send;
    if (q->u.queue.tail)
        ((struct w32_message_node *)q->u.queue.tail)->next = n;
    else
        q->u.queue.head = n;
    q->u.queue.tail = n;
    queue_classes(q, bits, true);
    q->u.queue.changed |= bits;
    if (!send)
        q->u.queue.count++;
    w32_accounts.messages++;
    if (!send && bits!=W32_QS_POSTMESSAGE && play_runtime_input_queued)
        play_runtime_input_queued(target->process,n->message.message,n->message.wparam,n->message.time);
    w32_status_thread(target);
    w32_changed_wake();
    return 0;
}
static bool pointer_message(uint32_t message) { return message == 0xc || message == 0xd || message == 0x4a; }
/* fx-sshchk round 6: WM_WININICHANGE/WM_SETTINGCHANGE (0x1a) and
 * WM_DEVMODECHANGE (0x1b) carry an optional string (lParam NULL, or the
 * section, registry leaf or device name), which USER copies for a send to
 * another thread as Windows does for these messages (Wine 10.0
 * win32u/message.c message_pointer_flags and pack_message). The copy is a
 * NUL-terminated string; a raw pointer never reaches another process (it
 * would name the sender's memory), and such a message is never posted or
 * notified to another process (Microsoft, PostMessage: "message parameters
 * cannot include pointers"; Wine: ERROR_MESSAGE_SYNC_ONLY); only the
 * synchronous START/SEND copies it (fx-sshchk round 7). */
static bool string_message(uint32_t message) { return message == 0x1a || message == 0x1b; }
static struct w32_send *find_send(uint32_t token)
{
    for (struct w32_send *s = sends; s; s = s->next)
        if (s->token == token)
            return s;
    return 0;
}
static bool send_ready(void *arg)
{
    struct w32_send *s = arg;
    struct proc_thread *t = thread_id(s->sender);
    return s->replied || !t || t->process->state != PROC_LIVE || (w32_queue_bits(t) & W32_QS_SENDMESSAGE);
}
static uint32_t message_call(struct proc_thread *t, struct ciuki_w32_message_args *a)
{
    if (a->action == W32_MSG_INPUT_IDLE) {
        if (a->tid) {
            if (a->tid != t->tid || a->token) a->error = 87;
            else if (t->process->w32->gui && t->w32->queue && !w32_queue_bits(t)) {
                t->process->w32->input_idle = true;
                w32_start_finished(t->process);   /* fx-w32first2 */
                a->result = 1;
            }
            return 0;
        }
        struct w32_object *o = w32_lookup(t, a->token, W32_OBJ_PROCESS);
        struct process *p = o ? proc_find(o->id) : 0;
        a->result = W32_WAIT_FAILED;
        if (!p || !p->w32 || p->w32->identity != o || o->signalled || p->state != PROC_LIVE)
            a->error = 6;
        else if (!p->w32->gui)
            a->error = 1471; /* console subsystem: it never gets a queue */
        else
            /* fx-inst-acceptance: a GUI-subsystem child that has not created
             * its message queue yet is not idle: the caller waits for it (a
             * Windows 95/98 WinExec waits for the first GetMessage). The
             * wait ends on the latch, the timeout or the child's exit
             * (error 6 above on the next query). */
            a->result = p->w32->input_idle ? 0 : W32_WAIT_TIMEOUT;
        return 0;
    }
    if (a->bits & ~W32_QS_ALL) {
        a->error = 87;
        return 0;
    }
    if (a->action == W32_MSG_STATUS) {
        /* The Win16 host queries its workers' actual posted count before
         * queue admission. A targeted query observes without consuming QS
         * changed bits. Other processes' queues remain private. */
        struct proc_thread *target = a->tid ? thread_id(a->tid) : t;
        if (!target || target->process != t->process) { a->error = 5; return 0; }
        struct w32_object *q = queue_for(target, true);
        if (!q)
            a->error = 8;
        else {
            a->result = w32_queue_bits(target);
            a->token = q->u.queue.count;
            a->message.wparam = q->u.queue.changed;
            if (!a->tid) q->u.queue.changed &= ~(a->bits ? a->bits : W32_QS_ALL);
        }
        return 0;
    }
    if (a->action == W32_MSG_MARK || a->action == W32_MSG_QUIT) {
        struct proc_thread *target = a->action == W32_MSG_MARK && a->tid ? thread_id(a->tid) : t;
        if (!target || target->process != t->process) { a->error = 5; return 0; }
        struct w32_object *q = queue_for(target, true);
        if (!q) { a->error = 8; return 0; }
        if (a->action == W32_MSG_QUIT) {
            q->u.queue.quit = true; q->u.queue.quit_code = a->message.wparam;
            q->u.queue.changed |= W32_QS_POSTMESSAGE;
        } else {
            uint32_t mask = a->message.wparam;
            if (mask & ~W32_QS_ALL) { a->error = 87; return 0; }
            q->u.queue.changed |= a->bits & mask & ~q->u.queue.synthetic;
            q->u.queue.synthetic = (q->u.queue.synthetic & ~mask) | (a->bits & mask);
        }
        a->result = 1; w32_status_thread(target); w32_changed_wake(); return 0;
    }
    if (a->action == W32_MSG_CANCEL) {
        struct w32_send *s = find_send(a->token);
        if (!s || s->sender != t->tid) a->error = 6;
        else { send_free(s); a->result = 1; }
        return 0;
    }
    if (a->action == W32_MSG_POST) {
        struct proc_thread *target = thread_id(a->tid);
        if (!target)
            a->error = 1444;
        else if (!security_same(t->process,target->process) || !security_process_live(target->process))
            a->error = 5;
        else if (pointer_message(a->message.message))
            a->error = 87;
        else if (string_message(a->message.message) && a->message.lparam && target->process != t->process)
            a->error = 1159;   /* ERROR_MESSAGE_SYNC_ONLY */
        else {
            /* fx-winpos review, finding 2: the queue class of real input
             * (QS_KEY, QS_MOUSEMOVE, QS_MOUSEBUTTON, QS_HOTKEY) is set only
             * by the target's own process, whose USER turns its desktop
             * events into input messages; a post from another process, or
             * a class that is no single queue class of a posted or input
             * message, is an ordinary posted message. SELECT reports the
             * class (USER sends WM_PARENTNOTIFY for real input only). */
            uint32_t bits = a->bits & (W32_QS_KEY | W32_QS_MOUSEMOVE | W32_QS_MOUSEBUTTON |
                                       W32_QS_POSTMESSAGE | W32_QS_HOTKEY);
            if (!bits || bits != a->bits || (bits & (bits - 1)) || target->process != t->process)
                bits = W32_QS_POSTMESSAGE;
            a->error = enqueue(target, &a->message, bits, 0);
        }
        a->result = !a->error;
        return 0;
    }
    if (a->action == W32_MSG_GET || a->action == W32_MSG_SELECT) {
        struct w32_object *q = queue_for(t, true);
        if (!q) { a->error = 8; return 0; }
        bool select = a->action == W32_MSG_SELECT;
        uint32_t flags = select ? a->token : W32_SELECT_REMOVE;
        uint32_t window = a->message.window, lo = a->message.message, hi = a->message.wparam;
        uint32_t windows[256], count = select ? a->bytes / 4 : 0;
        if (select && ((a->bytes & 3) || count > 256 || flags & ~3u
            || (count && copy_from_user(windows, a->buffer, count * 4)))) {
            a->error = 87; return 0;
        }
        q->u.queue.changed &= ~(a->bits ? a->bits : W32_QS_ALL);
        struct w32_message_node **at = (struct w32_message_node **)&q->u.queue.head;
        while (*at && (!(*at)->send || (a->bits && !(a->bits & W32_QS_SENDMESSAGE)))) at = &(*at)->next;
        if (!*at && !(flags & W32_SELECT_SENT_ONLY)) {
            /* FIFO within each category; posted precedes hardware input. */
            for (unsigned pass = 0; pass < 2; pass++) {
                at = (struct w32_message_node **)&q->u.queue.head;
                while (*at) {
                    struct w32_message_node *n = *at;
                    bool match = n->message.message == 0x12 || !select || ((!window || window == n->message.window
                        || (window == UINT32_MAX && !n->message.window))
                        && ((!lo && !hi) || (n->message.message >= lo && n->message.message <= hi)));
                    if (select && count && n->message.message != 0x12) {
                        match = false;
                        for (unsigned i = 0; i < count; i++) if (windows[i] == n->message.window) match = true;
                        match = match && ((!lo && !hi) || (n->message.message >= lo && n->message.message <= hi));
                    }
                    bool posted = !!(n->bits & (W32_QS_POSTMESSAGE | W32_QS_HOTKEY));
                    if (!n->send && match && (!a->bits || (n->bits & a->bits)) && posted == (pass == 0)) break;
                    at = &n->next;
                }
                if (*at) break;
            }
        }
        struct w32_message_node *n = *at;
        if (!n) {
            a->token = 0; a->result = 0;
            if (q->u.queue.quit && !(flags & W32_SELECT_SENT_ONLY) && (!a->bits || (a->bits & W32_QS_POSTMESSAGE))) {
                a->message = (struct ciuki_w32_message){ .message = 0x12, .wparam = q->u.queue.quit_code };
                a->result = 1;
                if (flags & W32_SELECT_REMOVE) q->u.queue.quit = false;
            }
            return 0;
        }
        /* fx-winpos: SELECT reports the queue class of a posted or input
         * message in bits (USER sends WM_PARENTNOTIFY for real mouse input
         * only, as Windows does for hardware messages). */
        if (select && !n->send)
            a->bits = n->bits;
        if (select && !n->send && !(flags & W32_SELECT_REMOVE)) {
            a->message = n->message; a->token = 0; a->result = 1; return 0;
        }
        if (n->send) {
            if (a->bytes < n->send->bytes) {
                a->bytes = n->send->bytes;
                a->error = 122;
                return 0;
            }
            if (n->send->bytes && copy_to_user(a->buffer, n->send->buffer, n->send->bytes)) {
                a->error = 998;
                return 0;
            }
            n->send->delivered = true;
            a->token = n->send->token;
            a->bytes = n->send->bytes;
        } else {
            a->token = 0;
            q->u.queue.count--;
        }
        a->message = n->message;
        if (!n->send && n->bits!=W32_QS_POSTMESSAGE && play_runtime_input)
            play_runtime_input(t->process,n->message.message,n->message.wparam,n->message.time);
        if (n->send && n->send->bytes)
            a->message.lparam = a->buffer;
        a->result = 1;
        *at = n->next;
        if (q->u.queue.tail == n) {
            struct w32_message_node *tail = q->u.queue.head;
            while (tail && tail->next)
                tail = tail->next;
            q->u.queue.tail = tail;
        }
        node_free(q, n);
        return 0;
    }
    if (a->action == W32_MSG_REPLY) {
        struct w32_send *s = find_send(a->token);
        if (!s || s->receiver != t->tid || !s->delivered || s->replied) {
            a->error = 6;
            return 0;
        }
        if (s->output) {
            if (a->bytes > s->bytes) {
                a->error = 87;
                return 0;
            }
            if (a->bytes && copy_from_user(s->buffer, a->buffer, a->bytes)) {
                a->error = 998;
                return 0;
            }
        }
        s->value = a->message.lparam;
        s->replied = true;
        bool notify = s->notify;
        if (notify) send_free(s);
        w32_changed_wake();
        a->result = 1;
        return 0;
    }
    if (a->action != W32_MSG_SEND && a->action != W32_MSG_POLL_REPLY && a->action != W32_MSG_NOTIFY && a->action != W32_MSG_START) {
        a->error = 87;
        return 0;
    }
    struct w32_send *s = a->token ? find_send(a->token) : 0;
    if (a->token && (!s || s->sender != t->tid)) {
        a->error = 6;
        return 0;
    }
    if (!s) {
        if (a->action == W32_MSG_POLL_REPLY) {
            a->error = 6;
            return 0;
        }
        struct proc_thread *target = thread_id(a->tid);
        if (!target) {
            a->error = 1444;
            return 0;
        }
        if (!security_same(t->process,target->process) || !security_process_live(target->process)) {
            a->error=5; return 0;
        }
        if (a->bytes > 65536 || (!pointer_message(a->message.message) && !string_message(a->message.message) && a->bytes) ||
            !next_send) {
            a->error = 87;
            return 0;
        }
        if (pointer_message(a->message.message) && !a->bytes) {
            a->error = 87;
            return 0;
        }
        /* fx-sshchk round 7: a notify is asynchronous, so a string never
         * travels with it to another process (Microsoft, SendNotifyMessage:
         * "its message parameters cannot include pointers. Otherwise, the
         * operation will fail"; Wine 10.0 send_notify_message:
         * ERROR_MESSAGE_SYNC_ONLY). Only a synchronous send copies it;
         * USER's own notifications with a string stay in its process. */
        if (a->action == W32_MSG_NOTIFY && string_message(a->message.message) &&
            (a->bytes || a->message.lparam) && target->process != t->process) {
            a->error = 1159;   /* ERROR_MESSAGE_SYNC_ONLY */
            return 0;
        }
        if (string_message(a->message.message) && !a->bytes && a->message.lparam && target->process != t->process) {
            a->error = 87;   /* fx-sshchk round 6: a raw string pointer of another process */
            return 0;
        }
        s = queue_alloc(t->process, sizeof(*s));
        if (!s) {
            a->error = 8;
            return 0;
        }
        /* Reject documented pointer-bearing system messages outside the
         * explicit copied allowlist. Custom messages remain scalar records. */
        uint32_t m = a->message.message;
        if (target->process != t->process && (m == 1 || m == 0x81 || m == 0x24
            || m == 0x2b || m == 0x2c || m == 0x46 || m == 0x47 || m == 0x83)) {
            queue_free(t->process, s, sizeof(*s)); a->error = 87; return 0;
        }
        s->notify = a->action == W32_MSG_NOTIFY;
        s->payer = t->process;
        s->token = next_send++;
        s->sender = t->tid;
        s->receiver = target->tid;
        s->bytes = a->bytes;
        s->output = a->message.message == 0xd;
        if (a->bytes) {
            s->buffer = queue_alloc(t->process, a->bytes);
            if (!s->buffer) {
                queue_free(t->process, s, sizeof(*s));
                a->error = 1816;
                return 0;
            }
            if (!s->output && copy_from_user(s->buffer, a->buffer, a->bytes)) {
                queue_free(t->process, s->buffer, s->bytes);
                queue_free(t->process, s, sizeof(*s));
                a->error = 998;
                return 0;
            }
            if (string_message(m) && ((const char *)s->buffer)[a->bytes - 1]) {   /* fx-sshchk round 6 */
                queue_free(t->process, s->buffer, s->bytes);
                queue_free(t->process, s, sizeof(*s));
                a->error = 87;
                return 0;
            }
        }
        s->next = sends;
        sends = s;
        a->token = s->token;
        a->error = enqueue(target, &a->message, W32_QS_SENDMESSAGE, s);
        if (a->error) {
            send_free(s);
            return 0;
        }
    }
    if (s->notify) { a->token = 0; a->result = 1; return 0; }
    if (a->action == W32_MSG_START) { a->result = W32_WAIT_PENDING; return 0; }
    /* Returning SENT is an explicit user-dispatch continuation: kernel32 must
     * drain sent records, reply and re-enter SEND with this token. No callback
     * is ever invoked from this blocked kernel invocation. */
    while (!s->replied && t->process->state == PROC_LIVE) {
        if (w32_queue_bits(t) & W32_QS_SENDMESSAGE) {
            a->result = W32_WAIT_SENT;
            return 0;
        }
        if (a->action == W32_MSG_POLL_REPLY) {
            a->result = W32_WAIT_PENDING;
            return 0;
        }
        kwait_wait_until(&w32_changed, send_ready, s, w32_now() + 1);
    }
    a->error = s->error;
    a->result = s->value;
    if (s->output && !a->error && s->bytes && copy_to_user(a->buffer, s->buffer, s->bytes)) {
        a->error = 998;
        return 0;
    }
    send_free(s);
    a->token = 0;
    return 0;
}
/* fx-q3msg: every call leaves the caller's record current, and the record of
 * the thread it named (POST, SEND, MARK, STATUS); MARK of another thread and
 * an enqueue publish before their wake. INPUT_IDLE publishes the latch. */
uint32_t w32_message_call(struct proc_thread *t, struct ciuki_w32_message_args *a)
{
    uint32_t tid = a->tid, action = a->action;
    uint32_t status = message_call(t, a);
    /* fx-sclat: a PeekMessage/GetMessage that found a message ends here,
     * after its pump (proc/lease_input.c, the latency record's split). */
    if (action == W32_MSG_SELECT && !status && !a->error && a->result && lease_input_message_call)
        lease_input_message_call(t->process, t->tid, LEASE_CALL_END);
    w32_status_thread(t);
    if (tid && tid != t->tid && action != W32_MSG_INPUT_IDLE) w32_status_thread(thread_id(tid));
    if (action == W32_MSG_INPUT_IDLE && t->process->w32) w32_status_process(t->process);
    return status;
}
