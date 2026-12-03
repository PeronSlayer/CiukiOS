/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: call 107 CIUKI_SYS_PCCARD (docs/design/pccard-cardbus.md 8),
 * its own unit since round 2 so the host tests reach its policy
 * (tests/host/pcmcia/syscall_test.c): QUERY for any caller; STOP for the
 * interactive session or SYSTEM, as USB safe removal (media_dev.c
 * MEDIA_SAFE_REMOVE; lead decision, round 2 item 4). */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/kpages.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/security_device.h>
#include "kernel_platform.h"
/* The record is the caller's own page (round 2: round 1 shared one static
 * buffer, which a QUERY could overwrite while a STOP slept). */
static int control(struct process *p, struct ciuki_pccard_control *c, uint32_t address, uint32_t bytes)
{
    int e = copy_from_user(c, address, 6 * sizeof(uint32_t));
    if (e) return e;
    if (c->version != CIUKI_PCCARD_VERSION || c->size != bytes) return -EINVAL;
    if (c->operation == CIUKI_PCCARD_STOP) {
        /* As USB safe removal (media_dev.c MEDIA_SAFE_REMOVE): the
         * interactive session or SYSTEM. */
        if (!security_device_session(p) && !security_device_system(p)) return -EACCES;
        c->result = pccard_kernel_stop(c->socket);
    } else if (c->operation != CIUKI_PCCARD_QUERY) {
        return -EINVAL;
    } else c->result = 0;
    pccard_kernel_query(&c->info);
    return copy_to_user(address, c, sizeof(*c));
}
int pccard_syscall(uint32_t address, uint32_t bytes)
{
    struct process *p = proc_current();
    if (bytes != sizeof(struct ciuki_pccard_control)) return -EINVAL;
    if (!p || address > UINT32_MAX - bytes || !ua_range(p->memory, address, bytes, PROT_READ | PROT_WRITE)) return -EFAULT;
    struct ciuki_pccard_control *c = kpages_alloc(sizeof(*c));
    if (!c) return -ENOMEM;
    int e = control(p, c, address, bytes);
    kpages_free(c, sizeof(*c));
    return e;
}
