/* SPDX-License-Identifier: MIT
 * fx-i915 round 2: one copied control record per libdrm request (wire.h).
 * In a 32-bit address space every request is a CIUKI_DRM_CONTROL_REF whose
 * resource is the Linux ioctl number and whose argument is libdrm's own
 * record (ciuki_drm_ioctl_ref): the kernel copies it once and copies the
 * reply bytes back; the user pointers inside the record are copied by the
 * kernel's i915 port at the upstream copy_from_user sites. A 64-bit host
 * model cannot name its memory in 32-bit fields and calls the port in
 * process instead of using this encoder. */
#include "driver.h"
#include "wire.h"
int cm_i915_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes)
{
    if(!data || bytes!=sizeof(struct cm_i915_request)) return -22;
    const struct cm_i915_request *r=data;
    if(!r->argument || !r->bytes || r->bytes>CM_I915_ARGUMENT_MAX || r->command!=command) return -22;
#if UINTPTR_MAX<=0xffffffffu
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CONTROL_REF,.resource=command};
    struct ciuki_drm_ioctl_ref ref={(uint32_t)(uintptr_t)r->argument,r->bytes,0,0};
    a.bytes=sizeof(ref);
    return exchange(opaque,&a,&ref);
#else
    (void)opaque;(void)exchange;
    return -95; /* EOPNOTSUPP */
#endif
}
