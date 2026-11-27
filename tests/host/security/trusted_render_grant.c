/* SPDX-License-Identifier: GPL-2.0-only
 * Real grant policy with only the IRQ/physical-map boundary stubbed. Pixel providers
 * call this boundary for every batch, rather than accepting all batches. */
#include <stdint.h>
#define CIUKI_CPU_H
#define P2V(p) ((void *)(uintptr_t)(p))
static inline uint32_t irq_save(void) { return 0; }
static inline void irq_restore(uint32_t flags) { (void)flags; }
#include "../../../src/kernel/proc/grants.c"
int render_batch_authorized(int active)
{
    struct process p={.pid=7,.state=PROC_LIVE};
    struct desktop_description grant={.kind=DESKTOP_DISPLAY,.owner=7,
        .maximum=PROT_WRITE,.grant_trusted=true};
    trusted_owner=7;
    console_trusted=active!=0;
    return grant_batch_authorized(&p,&grant);
}
