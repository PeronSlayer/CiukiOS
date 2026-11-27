/* SPDX-License-Identifier: MIT
 * fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 1): in a 32-bit
 * address space (CiukiOS, i686 host builds) the record travels as a
 * CIUKI_DRM_CONTROL_REF (ciuki_drm_ioctl_ref): the header as the argument,
 * the vertex/stipple bytes after it as the data range, which the kernel
 * copies once into the DMA buffer upstream emits from (r128_mesa_control_ref)
 * instead of copying the whole record and then the vertices again. A 64-bit
 * host model sends the inline CONTROL record. Results return in the
 * render3d arguments either way. */
#include "driver.h"
#include "wire.h"
#include <string.h>
int cm_r128_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes)
{
    if (!data || bytes<sizeof(struct cm_r128_wire) || bytes>sizeof(struct cm_r128_wire)+CM_R128_BUFFER_BYTES)
        return -22;
    struct cm_r128_wire *w=data;
    if(w->version!=CM_R128_WIRE_VERSION || w->vertex_bytes!=bytes-sizeof(*w)) return -22;
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CONTROL,.resource=command,.bytes=(uint32_t)bytes};
#if UINTPTR_MAX<=0xffffffffu
    struct ciuki_drm_ioctl_ref r={(uint32_t)(uintptr_t)w,sizeof(*w),w->vertex_bytes ? (uint32_t)(uintptr_t)(w+1) : 0,w->vertex_bytes};
    a.kind=CIUKI_DRM_CONTROL_REF;a.bytes=sizeof(r);
    int e=exchange(opaque,&a,&r);
#else
    int e=exchange(opaque,&a,data);
#endif
    if(!e) { w->state.last_frame=a.sequence_lo;w->state.last_dispatch=a.sequence_hi; }
    return e;
}
