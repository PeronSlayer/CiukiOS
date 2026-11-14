/* SPDX-License-Identifier: MIT */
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
    int e=exchange(opaque,&a,data);
    if(!e) { w->state.last_frame=a.sequence_lo;w->state.last_dispatch=a.sequence_hi; }
    return e;
}
