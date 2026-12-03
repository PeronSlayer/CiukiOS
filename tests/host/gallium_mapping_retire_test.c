/* SPDX-License-Identifier: MIT */
#include <sys/mman.h>
#include <errno.h>
#include <assert.h>
#include <stdio.h>
#include "cg_drm.h"

struct owner { unsigned refuse, maps, unmaps; unsigned char data[4096]; };
static int transport(void *opaque, unsigned request, void *data, size_t bytes)
{
    struct owner *o = opaque;
    assert(bytes == CG_DRM_IOC_SIZE(request));
    if (request == CG_DRM_IOCTL_MAP) {
        struct cg_drm_map *q = data;
        assert(q->bytes == sizeof(o->data)); q->address = (uintptr_t)o->data; o->maps++; return 0;
    }
    assert(request == CG_DRM_IOCTL_UNMAP);
    struct cg_drm_unmap *q = data;
    assert(q->address == (uintptr_t)o->data && q->bytes == sizeof(o->data));
    if (o->refuse) return -EBUSY;
    o->unmaps++; return 0;
}
int main(void)
{
    struct owner a = {0}, b = {0};
    struct cm_display d = {.driver = 11, .opaque = &a, .ioctl = transport};
    int fd = cg_drm_open(&d); assert(fd >= 0);
    void *view = cg_drm_mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    assert(view == a.data && cg_drm_retire(&a) == -EBUSY);
    cg_drm_close(fd);
    d.opaque = &b; fd = cg_drm_open(&d); assert(fd >= 0);
    assert(cg_drm_mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0) == b.data);
    a.refuse = 1;
    assert(cg_drm_munmap(view, 4096) == -1 && errno == EBUSY);
    assert(cg_drm_retire(&a) == -EBUSY && !a.unmaps && !b.unmaps);
    assert(cg_drm_munmap(view, 2048) == -1 && errno == EINVAL);
    a.refuse = 0;
    assert(!cg_drm_retire(&a) && a.unmaps == 1 && !b.unmaps);
    assert(!cg_drm_retire(&a) && a.unmaps == 1);
    assert(cg_drm_retire(&b) == -EBUSY);
    cg_drm_close(fd);
    assert(!cg_drm_retire(&b) && b.unmaps == 1);
    puts("PASS Gallium mappings: refused UNMAP retained, exact extent/callback after fd reuse, active owner refusal, isolated retirement/retry");
    return 0;
}
