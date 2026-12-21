/* SPDX-License-Identifier: MIT */
#include "driver.h"
#include "../../../../third_party/linux-dri1-drm/i810/i810_drm.h"
#include "wire.h"
#include "glx_wire.h"
int cm_i810_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes)
{
    if(command==CM_I810_GLX_COMMAND){
        if(bytes<sizeof(struct cm_i810_glx_wire) || bytes>65536 || !data)return -22;
    } else if(bytes<sizeof(struct cm_i810_wire) || bytes>sizeof(struct cm_i810_wire)+4096u || !data) return -22;
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CONTROL,.resource=command,.bytes=(unsigned)bytes};
    return exchange(opaque,&a,data);
}
