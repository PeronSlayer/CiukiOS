/* SPDX-License-Identifier: MIT
 * fx-mesanv: one copied control record per libdrm request (wire.h). */
#include "driver.h"
#include "wire.h"
int cm_nouveau_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes)
{
    if(!data || bytes<sizeof(struct cm_nouveau_wire) || bytes>CM_NOUVEAU_WIRE_LIMIT) return -22;
    struct cm_nouveau_wire *w=data;
    if(w->version!=CM_NOUVEAU_WIRE_VERSION || w->command!=command || w->bytes!=bytes-sizeof(*w)) return -22;
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CONTROL,.resource=command,.bytes=(uint32_t)bytes};
    return exchange(opaque,&a,data);
}
