/* SPDX-License-Identifier: GPL-2.0-only
 * Host equivalent of the binding's copied-request dispatch. Callers still
 * own user-copy simulation, safety counters and fault-injecting allocators. */
#ifndef CIUKI_HOST_VOODOO_TRANSPORT_H
#define CIUKI_HOST_VOODOO_TRANSPORT_H
#include <stdlib.h>
#include "../../src/kernel/drivers/video/voodoo/voodoo_owner.h"
static void *voodoo_host_allocate(void *ctx, size_t bytes) { (void)ctx; return malloc(bytes); }
static void voodoo_host_free(void *ctx, void *p) { (void)ctx; free(p); }
static int voodoo_host_control(struct voodoo_owner *o, uint32_t pid, unsigned command, void *p, uint32_t bytes)
{
    const struct cg_ini_memory memory = {NULL, voodoo_host_allocate, voodoo_host_free};
    if (command == CM_VOODOO_OPEN_VIDEO) return voodoo_owner_control_video(o, pid, p, bytes, &memory);
    if (command == CM_VOODOO_PAIR_VIDEO) return voodoo_owner_pair_video(o, pid, p, bytes);
    if (command == CM_VOODOO_QUERY_VIDEO) return voodoo_owner_query_video(o, pid, p, bytes, &memory);
    if (command == CM_VOODOO_OPEN_INI || command == CM_VOODOO_QUERY_INI)
        return voodoo_owner_control_ini(o, pid, command, p, bytes, &memory);
    return voodoo_owner_control(o, pid, command, p, bytes);
}
#endif
