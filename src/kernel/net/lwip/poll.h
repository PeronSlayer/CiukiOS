/* Per-invocation poll capture, owned by the caller's kernel stack.
 * fx-pollherd: it is also the call's poll_wqueues (Linux v6.12
 * fs/select.c): one poll entry per descriptor on its object's head, the
 * table that wakes once, the call's own wait and its place on the list of
 * blocked polls (fd and signal wakes). ciuki/pollwait.h.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LWIP_POLL_H
#define CIUKI_LWIP_POLL_H
#include <ciuki/net_stack.h>
#include <ciuki/pollwait.h>
#include "lwip/sys.h"
struct poll_operation {
    struct proc_object *objects[CIUKI_OPEN_MAX];
    unsigned generations[CIUKI_OPEN_MAX], count;
    struct proc_thread *thread;
    void (*outer_cleanup)(void *);
    void *outer_operation;
    /* fx-pollherd */
    struct poll_entry entries[CIUKI_OPEN_MAX];
    struct poll_table table;
    struct cu_waiter waiter;
    struct poll_operation *next;        /* blocked polls (sockets.c `pollers`) */
    struct process *process;
    const struct task *task;            /* the polling task (signals) */
    uint32_t fds[(CIUKI_OPEN_MAX + 31) / 32]; /* descriptors polled (POLLNVAL) */
    unsigned device_seen;               /* device sequence at the last scan */
    bool devices;                       /* an entry on the device head */
    bool registered;                    /* entries added (first blocking scan done) */
    bool linked;                        /* on `pollers` */
    bool waiter_ready;                  /* cu_waiter_init done */
};
#endif
