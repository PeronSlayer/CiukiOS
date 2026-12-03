/* The real unified libdrm core beside the original Intel BO library.
 * Kept separate from the Linux UAPI fixture's headers. SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "xddx_dri.h"
#include "xddx_drm.h"
#include <assert.h>
#include <stdlib.h>
#include <stdint.h>

static struct xddx owner;
static struct xddx_services services;
static unsigned live;
static void *allocate(void *ctx, size_t bytes)
{
    (void)ctx;
    void *p = calloc(1, bytes);
    if (p) live++;
    return p;
}
static void release(void *ctx, void *p, size_t bytes)
{ (void)ctx; (void)bytes; assert(live); live--; free(p); }
int i915_core_begin(const struct xddx_drm_ops *ops, void *ctx)
{
    assert(!xddx_current && !live);
    memset(&owner, 0, sizeof(owner));
    services = (struct xddx_services){.alloc = allocate, .free = release, .drm = ops, .drm_ctx = ctx};
    owner.sv = &services; xddx_current = &owner;
    return drmOpen("i915", NULL);
}
void *i915_core_file(int fd) { return xddx_drm_file_of(fd); }
int i915_core_ioctl(int fd, unsigned long command, void *argument) { return drmIoctl(fd, command, argument); }
int i915_core_unmap(void *address, size_t bytes) { return xddx_munmap(address, bytes); }
int i915_core_error(void) { return *xddx_errno_location(); }
int i915_core_close(int fd) { return drmClose(fd); }
int i915_core_end(void)
{
    int e = xddx_drm_fini(&owner);
    if (e) return e;
    xddx_free_all(); xddx_current = NULL;
    assert(!live);
    return 0;
}
