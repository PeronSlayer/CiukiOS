/* Internal native/Win32 consumer attachment to the bound display owner.
 * No public ABI, PCI discovery, framebuffer mapping or presentation grant.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/display_driver.h>
#include <ciuki/fbdev.h>
#include "render3d.h"
int render3d_native_prepare(void)
{
    struct display_binding_ref ref;
    if (!display_driver_enter(&ref)) return -ENODEV;
    const struct display_driver *driver=display_driver_bound();
    const struct fb_device *fb=fbdev_get();
    const struct render3d_family *family=driver ? driver->render3d : 0;
    const struct render3d_backend *b=family && family->status==R3D_UNQUALIFIED && family->backend ? family->backend() : 0;
    int result=b && b->prepare && fb && fb->present ? b->prepare(fb->generation) : -ENODEV;
    display_driver_leave(&ref);
    return result;
}
/* fx-glqual: read-only, for the metadata QUERY (core/render3d_transport.c):
 * true while the bound owner's admission of the current mode is still in
 * progress. Never starts or waits for qualification (wine9-direct3d-port.md,
 * Private capability query: no native_prepare on a QUERY).
 * fx-hlpanic: may sleep (render3d_backend.admission_pending takes the fbdev
 * presenter kmutex): thread context, interrupts enabled. */
bool render3d_native_pending(void)
{
    struct display_binding_ref ref;
    if (!display_driver_enter(&ref)) return false;
    const struct display_driver *driver=display_driver_bound();
    const struct fb_device *fb=fbdev_get();
    const struct render3d_family *family=driver ? driver->render3d : 0;
    const struct render3d_backend *b=family && family->status==R3D_UNQUALIFIED && family->backend ? family->backend() : 0;
    bool result=b && b->admission_pending && fb && fb->present && fb->generation && b->admission_pending(fb->generation);
    display_driver_leave(&ref);
    return result;
}
int render3d_native_init(struct render3d_service *s,const struct render3d_host *host)
{
    if (!s || !host || !host->alloc || !host->free || !host->now_us) return -EINVAL;
    struct display_binding_ref ref;
    if (!display_driver_enter(&ref)) return -ENODEV;
    const struct display_driver *driver=display_driver_bound();
    const struct fb_device *fb=fbdev_get();
    if (!fb || !fb->present || !fb->generation) { display_driver_leave(&ref); return -ENODEV; }
    const struct render3d_family *family=driver ? driver->render3d : 0;
    const struct render3d_backend *b=family && family->status==R3D_UNQUALIFIED && family->backend ? family->backend() : 0;
    if (b && b->attach) {
        int e=b->attach(s,host,fb->generation);
        if (!e || (e!=-EOPNOTSUPP && e!=-ENODEV)) { display_driver_leave(&ref); return e; }
    }
    render3d_init(s,host,fb->generation,0,0,(struct render3d_extent){0});
    display_driver_leave(&ref);
    return 0;
}
/* A query can have created the software service while background qualification
 * was still pending. Attach when it is empty; never promote existing software
 * contexts or discard their attachments, fences or presentation authority. */
int render3d_native_refresh(struct render3d_service *s)
{
    if (s && s->quarantined && s->backend && s->backend->recover_service) {
        struct display_binding_ref ref;
        if (!display_driver_enter(&ref)) return -ENODEV;
        int error=s->backend->recover_service(s,s->device);
        display_driver_leave(&ref);
        if (error) return error;
    }
    if (!s || s->backend || s->queued || s->busy || s->quarantined || s->ram_bytes) return 0;
    for (unsigned i=0;i<R3D_CONTEXTS;i++) if (s->contexts[i].live) return 0;
    struct display_binding_ref ref;
    if (!display_driver_enter(&ref)) return -ENODEV;
    const struct display_driver *driver=display_driver_bound();
    const struct fb_device *fb=fbdev_get();
    if (!fb || !fb->present || fb->generation!=s->generation) { display_driver_leave(&ref); return 0; }
    const struct render3d_family *family=driver ? driver->render3d : 0;
    const struct render3d_backend *b=family && family->status==R3D_UNQUALIFIED && family->backend ? family->backend() : 0;
    if (!b || !b->attach) { display_driver_leave(&ref); return 0; }
    struct render3d_host host=s->host;
    uint32_t next=s->next_handle;
    uint64_t sequence=s->sequence;
    int e=b->attach(s,&host,s->generation);
    if (!e) { s->next_handle=next; s->sequence=sequence; }
    /* EBUSY did not settle the attachment: the worker must keep a pending
     * admission's zero-feature answer transient until a later refresh. */
    display_driver_leave(&ref);
    return e==-ENODEV || e==-EOPNOTSUPP ? 0 : e;
}
