/* Per-invocation poll capture, owned by the caller's kernel stack.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LWIP_POLL_H
#define CIUKI_LWIP_POLL_H
#include <ciuki/net_stack.h>
struct poll_operation {
    struct proc_object *objects[CIUKI_OPEN_MAX];
    unsigned generations[CIUKI_OPEN_MAX], count;
    struct proc_thread *thread;
    void (*outer_cleanup)(void *);
    void *outer_operation;
};
#endif
