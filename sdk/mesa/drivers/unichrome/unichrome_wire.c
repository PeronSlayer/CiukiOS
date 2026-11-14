/* SPDX-License-Identifier: MIT; copied private encoding, no client pointers. */
#include "driver.h"
#include "via_drm.h"
int cm_unichrome_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes)
{
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CONTROL,.resource=command};
    if(command==DRM_VIA_PCICMD || command==DRM_VIA_CMDBUFFER) {
        if(bytes!=sizeof(drm_via_cmdbuffer_t)) return -22;
        const drm_via_cmdbuffer_t *b=data;
        if(!b->buf || !b->size || b->size>60000 || (b->size&3)) return -22;
        a.bytes=(unsigned)b->size;
        return exchange(opaque,&a,b->buf);
    }
    if(command==DRM_VIA_ALLOCMEM || command==DRM_VIA_FREEMEM) {
        if(bytes!=sizeof(drm_via_mem_t)) return -22;
        drm_via_mem_t *m=data;
        if(m->index>UINT32_MAX || m->offset>UINT32_MAX) return -22;
        uint32_t wire[4]={m->type,m->size,(uint32_t)m->index,(uint32_t)m->offset};
        a.bytes=sizeof(wire);int e=exchange(opaque,&a,wire);
        if(!e) { m->index=wire[2];m->offset=wire[3]; }
        return e;
    }
    if(command==DRM_VIA_FLUSH && !bytes) return exchange(opaque,&a,NULL);
    return -95;
}
