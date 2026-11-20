/* SPDX-License-Identifier: MIT */
#include "driver.h"
#include "wire.h"
#include <string.h>
int cm_mach64_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes)
{
    if (!data || bytes<sizeof(struct cm_mach64_wire) || bytes>sizeof(struct cm_mach64_wire)+CM_MACH64_BUFFER_BYTES)
        return -22;
    struct cm_mach64_wire *w=data;
    if(w->version!=CM_MACH64_WIRE_VERSION || w->payload_bytes!=bytes-sizeof(*w)) return -22;
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CONTROL,.resource=command,.bytes=(uint32_t)bytes};
    int e=exchange(opaque,&a,data);
    /* The kernel's result word (GETPARAM) returns in sequence_lo. */
    if(!e) w->argument[7]=a.sequence_lo;
    return e;
}
