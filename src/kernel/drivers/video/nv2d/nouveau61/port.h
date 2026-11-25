/* SPDX-License-Identifier: MIT
 * fx-nv30 round 1: the port environment shared by port.c (Linux services),
 * excluded.c and device.c (the seam). Not seen by upstream units. */
#ifndef CIUKI_NV61_PORT_H
#define CIUKI_NV61_PORT_H
#include "nv61.h"

#define CIUKI_NV61_WINDOWS 16
#define CIUKI_NV61_EXCLUDED_MAX 32

struct ciuki_nv61_window {
    uintptr_t cookie;
    u32 size, offset;
    int bar;
};

struct ciuki_nv61_env {
    struct nv61_io io;
    struct nv61_config cfg;
    struct ciuki_nv61_window windows[CIUKI_NV61_WINDOWS];
    u32 cookie_next;
    unsigned int irq;
    irq_handler_t irq_handler;
    void *irq_dev;
    struct list_head works;
    int delivering, quarantined;
    long allocations, pages;
    const char *excluded[CIUKI_NV61_EXCLUDED_MAX];
    unsigned excluded_count;
    struct nv61_stats stats;
};

/* The environment of the operation in progress (device.c sets it). */
extern struct ciuki_nv61_env *ciuki_nv61_env;
void ciuki_nv61_log(const char *text);
void ciuki_nv61_deliver(void);
/* excluded.c: records a call of an entry point outside this round. */
int ciuki_nv61_excluded(const char *name);
#endif
