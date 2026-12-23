/* SPDX-License-Identifier: MIT; copied private encoding, no client pointers.
 * fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 1): in a 32-bit
 * address space (CiukiOS, i686 host builds) every command is a
 * CIUKI_DRM_CONTROL_REF naming Mesa's own memory (ciuki_drm_ioctl_ref): the
 * command words of PCICMD/CMDBUFFER as the data range (Linux's
 * drm_via_cmdbuffer_t buf/size, copied once by the kernel's
 * via_dispatch_pci_cmdbuffer), ALLOCMEM/FREEMEM's four words as the
 * argument, written back by the kernel as Linux copies the _IOWR
 * drm_via_mem_t back. A 64-bit host model keeps the inline CONTROL record.
 * fx-viadrm: DMA_INIT and CMDBUF_SIZE records of the complete module. */
#include "driver.h"
#include "via_drm.h"
#if UINTPTR_MAX<=0xffffffffu
#define CM_UNICHROME_REF 1
#else
#define CM_UNICHROME_REF 0
#endif
static int send(void *opaque,cm_exchange exchange,struct ciuki_w32_render3d_args *a,void *argument,uint32_t argument_bytes,
                const void *data,uint32_t data_bytes)
{
#if CM_UNICHROME_REF
    struct ciuki_drm_ioctl_ref r={(uint32_t)(uintptr_t)argument,argument_bytes,(uint32_t)(uintptr_t)data,data_bytes};
    a->kind=CIUKI_DRM_CONTROL_REF;a->bytes=argument_bytes || data_bytes ? sizeof(r) : 0;
    return exchange(opaque,a,a->bytes ? &r : NULL);
#else
    a->kind=CIUKI_DRM_CONTROL;
    if(data_bytes) { a->bytes=data_bytes;return exchange(opaque,a,(void *)data); }
    a->bytes=argument_bytes;return exchange(opaque,a,argument);
#endif
}
int cm_unichrome_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes)
{
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CONTROL,.resource=command};
    if(command==DRM_IOCTL_ADD_CTX || command==DRM_IOCTL_LOCK || command==DRM_IOCTL_UNLOCK) {
        /* Original drm_ctx/drm_lock each contain two 32-bit words on both
         * hosts and i686; the existing copied transport carries them whole. */
        if(!data || bytes!=8) return -22;
        return send(opaque,exchange,&a,data,8,NULL,0);
    }
    if(command==CIUKI_DRM_IOCTL_MAP || command==CIUKI_DRM_IOCTL_UNMAP) {
        uint32_t expected=command==CIUKI_DRM_IOCTL_MAP ? sizeof(struct ciuki_drm_map) : sizeof(struct ciuki_drm_unmap);
        if(!data || bytes!=expected) return -22;
        return send(opaque,exchange,&a,data,(uint32_t)bytes,NULL,0);
    }
    if(command==DRM_VIA_PCICMD || command==DRM_VIA_CMDBUFFER) {
        if(bytes!=sizeof(drm_via_cmdbuffer_t)) return -22;
        const drm_via_cmdbuffer_t *b=data;
        if(!b->buf || !b->size || b->size>60000 || (b->size&3)) return -22;
        return send(opaque,exchange,&a,NULL,0,b->buf,(uint32_t)b->size);
    }
    if(command==DRM_VIA_ALLOCMEM || command==DRM_VIA_FREEMEM) {
        if(bytes!=sizeof(drm_via_mem_t)) return -22;
        drm_via_mem_t *m=data;
        if(m->index>UINT32_MAX || m->offset>UINT32_MAX) return -22;
        uint32_t wire[4]={m->type,m->size,(uint32_t)m->index,(uint32_t)m->offset};
        int e=send(opaque,exchange,&a,wire,sizeof(wire),NULL,0);
        if(!e) { m->index=wire[2];m->offset=wire[3]; }
        return e;
    }
    if(command==DRM_VIA_FLUSH && !bytes) return send(opaque,exchange,&a,NULL,0,NULL,0);
    /* fx-viadrm (docs/design/via-drm-complete.md section 9): i686 UAPI
     * records, written back as Linux copies an _IOWR argument back. */
    if(command==DRM_VIA_DMA_INIT) {
        if(bytes!=sizeof(drm_via_dma_init_t)) return -22;
        drm_via_dma_init_t *d=data;
        if(d->offset>UINT32_MAX || d->size>UINT32_MAX || d->reg_pause_addr>UINT32_MAX) return -22;
        uint32_t wire[4]={(uint32_t)d->func,(uint32_t)d->offset,(uint32_t)d->size,(uint32_t)d->reg_pause_addr};
        return send(opaque,exchange,&a,wire,sizeof(wire),NULL,0);
    }
    if(command==DRM_VIA_CMDBUF_SIZE) {
        if(bytes!=sizeof(drm_via_cmdbuf_size_t)) return -22;
        drm_via_cmdbuf_size_t *z=data;
        uint32_t wire[3]={(uint32_t)z->func,(uint32_t)z->wait,z->size};
        int e=send(opaque,exchange,&a,wire,sizeof(wire),NULL,0);
        z->size=wire[2];
        return e;
    }
    return -95;
}
