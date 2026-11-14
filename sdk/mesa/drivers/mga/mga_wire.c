/* SPDX-License-Identifier: MIT */
#include "driver.h"
#include "mga_wire.h"
#include <stdlib.h>
#include <string.h>
int cm_mga_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes) {
    if(bytes>70000 || (bytes && !data)) return -22;
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CONTROL,.resource=command,.bytes=(uint32_t)bytes};
    return exchange(opaque,&a,data);
}
