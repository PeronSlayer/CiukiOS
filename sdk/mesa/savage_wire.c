/* SPDX-License-Identifier: MIT
 * Family-specific, pointer-free encoding of the Linux Savage UAPI. */
#include "driver.h"
#include "savage_drm.h"
#include <stdlib.h>
#include <string.h>
int cm_savage_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes) {
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CONTROL,.resource=command};
    if(command==DRM_SAVAGE_BCI_CMDBUF) {
        if(bytes!=sizeof(drm_savage_cmdbuf_t)) return -22;
        const drm_savage_cmdbuf_t *b=data;
        uint64_t size=sizeof(struct ciuki_drm_cmdbuf)+(uint64_t)b->size*8+b->vb_size+(uint64_t)b->nbox*8;
        if(size>327680 || b->dma_idx || b->discard) return -22;
        unsigned char *buffer=malloc((size_t)size); if(!buffer) return -12;
        struct ciuki_drm_cmdbuf header={b->size*8,b->vb_size,b->vb_stride,b->nbox};
        memcpy(buffer,&header,sizeof(header));
        unsigned at=sizeof(header);
        if(b->size) memcpy(buffer+at,b->cmd_addr,b->size*8); at+=b->size*8;
        if(b->vb_size) memcpy(buffer+at,b->vb_addr,b->vb_size); at+=b->vb_size;
        if(b->nbox) memcpy(buffer+at,b->box_addr,b->nbox*8);
        a.bytes=(unsigned)size; int e=exchange(opaque,&a,buffer); free(buffer); return e;
    }
    if(command==DRM_SAVAGE_BCI_EVENT_EMIT || command==DRM_SAVAGE_BCI_EVENT_WAIT) {
        if(bytes!=sizeof(drm_savage_event_emit_t)) return -22;
        drm_savage_event_emit_t *event=data;
        a.sequence_lo=event->count; a.format=event->flags;
        int e=exchange(opaque,&a,NULL); if(!e) event->count=a.sequence_lo; return e;
    }
    if(command==DRM_SAVAGE_BCI_INIT) {
        if(bytes!=sizeof(drm_savage_init_t)) return -22;
        a.format=((drm_savage_init_t *)data)->func;
        return exchange(opaque,&a,NULL);
    }
    return -22;
}
