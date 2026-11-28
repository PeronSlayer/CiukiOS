/* fx-pollherd: the wait queues of native poll() (select() is poll() in the
 * SDK, sdk/libciuki/socket.c).
 *
 * The design is Linux v6.12's (fs/select.c, include/linux/poll.h,
 * include/linux/wait.h; docs/design/win32-personality-contract.md,
 * "Amendment fx-pollherd"):
 * - every pollable object owns a head (wait_queue_head_t): a channel side,
 *   an anonymous or named pipe side, a mailslot, a socket, and two class
 *   heads, the listening descriptors and the devices (input, mixer, media,
 *   session, /dev/net, directory watches, IPX sockets);
 * - poll() registers one entry per polled descriptor on that object's head
 *   (__pollwait) with the requested events plus POLLERR|POLLHUP as its key
 *   (do_pollfd's `filter`), on its first pass only (do_poll clears
 *   pt->_qproc after the first pass) and never for a timeout of 0;
 * - a change wakes only its object's head, with the events that may have
 *   become true (wake_up_poll(&wq, events)); an entry whose key has none of
 *   them is skipped (pollwake: `if (key && !(key_to_poll(key) & entry->key))
 *   return 0;`); events 0 is Linux's NULL key and wakes every entry
 *   (pipe_release's wake_up_interruptible_all);
 * - one poll call wakes once however many of its objects change: the
 *   table's `triggered` flag (poll_wqueues.triggered, set by __pollwake,
 *   cleared by poll_schedule_timeout before the next scan).
 *
 * Exclusion: every function here runs with the caller's short exclusion
 * held, irq_save in the kernel (sys_arch_protect is irq_save there) and the
 * fixture's lock in host harnesses. Nothing here sleeps, allocates or takes
 * a lock. poll_wake runs in thread context: a table's wake makes its task
 * runnable (core/sync.c wait_wake). Interrupt-context publishers use the
 * device class (net_input_changed), which defers its walk.
 *
 * Kernel internal: no ABI record, syscall or constant.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_POLLWAIT_H
#define CIUKI_POLLWAIT_H
#include <stdbool.h>
#include <stdint.h>

struct process;
struct task;
struct poll_table;
struct poll_head;
/* One polled descriptor of one poll call (struct poll_table_entry). It lives
 * in the caller's poll_operation and is on its head's list from the first
 * scan until the poll returns or is abandoned. */
struct poll_entry {
    struct poll_entry *next;
    struct poll_head *head;
    struct poll_table *table;
    uint32_t key;                       /* requested events | POLLERR | POLLHUP */
};
/* The poll entries of one object (wait_queue_head_t). Zero is empty. */
struct poll_head {
    struct poll_entry *first;
};
/* One poll call (struct poll_wqueues). `wake` makes the sleeping caller
 * runnable; it is called with the exclusion held, once per sleep. The two
 * counters are for the measurement (docs/validation/fx-pollherd.md). */
struct poll_table {
    void (*wake)(struct poll_table *);
    void *owner;
    bool triggered;
    unsigned wakes;                     /* wake-ups delivered to this call */
    unsigned filtered;                  /* entries of this call skipped by key */
};

static inline void poll_table_setup(struct poll_table *t, void (*wake)(struct poll_table *), void *owner)
{
    t->wake = wake; t->owner = owner; t->triggered = false; t->wakes = t->filtered = 0;
}
/* __pollwait: entry `e` of table `t` joins head `h` with `key`. */
static inline void poll_entry_add(struct poll_table *t, struct poll_entry *e, struct poll_head *h, uint32_t key)
{
    e->head = h; e->table = t; e->key = key;
    e->next = h->first; h->first = e;
}
/* free_poll_entry: idempotent; an entry that never joined has head 0. */
static inline void poll_entry_remove(struct poll_entry *e)
{
    if (!e->head) return;
    for (struct poll_entry **at = &e->head->first; *at; at = &(*at)->next)
        if (*at == e) { *at = e->next; break; }
    e->head = 0; e->next = 0;
}
/* __pollwake: the call wakes once until it clears `triggered` to scan again. */
static inline void poll_table_trigger(struct poll_table *t)
{
    if (t->triggered) return;
    t->triggered = true;
    t->wakes++;
    if (t->wake) t->wake(t);
}
/* wake_up_poll(&head, events) with pollwake's key filter; events 0 wakes
 * every entry. A head nobody polls costs one load. */
static inline void poll_wake(struct poll_head *h, uint32_t events)
{
    for (struct poll_entry *e = h->first; e; e = e->next) {
        if (events && !(events & e->key)) { e->table->filtered++; continue; }
        poll_table_trigger(e->table);
    }
}

/* lwip/sockets.c (absent in harnesses without the native poll):
 * - net_poll_interrupt: the polls of `task`, or with task 0 every poll of
 *   process `p`, scan again (a caught signal, a stopping process), and a
 *   socket request of theirs re-tests its cancellation;
 * - net_poll_stats: the counters of the native poll (fx-pollherd). */
struct net_poll_stats {
    uint64_t sleeps, wakes, fd_wakes, interrupt_wakes, device_wakes, device_deferred;
    unsigned pollers;
};
void net_poll_interrupt(struct process *p, struct task *task) __attribute__((weak));
void net_poll_stats(struct net_poll_stats *out) __attribute__((weak));
/* proc/channel.c: the head of a channel, anonymous pipe, named pipe or
 * mailslot end, or of a listening descriptor (DESKTOP_LISTEN). */
struct desktop_description;
struct poll_head *channel_poll_head(struct desktop_description *) __attribute__((weak));
#endif
